/* motasglist.c - skeleton-animated models (MotModel: ".skl" skeletons posed from ".mta" key-frame
 * motions, blending, mirroring, two-bone IK) and motion assignment lists (MotAsgList: ".mal" files that
 * drive the hand / face / lip / prop motions of a pilot model from its body motion) (main.rel).
 *
 * port: the three file kinds:
 * - ".skl" stays big-endian in memory and is parsed by mot_model_init (the bone names point into the file);
 * - ".mta" motion files are converted into a native MotNameList with real pointers by their loaders (mot_mta_load
 *   at the end of this file, main/mta_file.h); MotBone.keys point at its MotKey arrays;
 * - ".mal": mot_asg_list_create converts the key and channel tables into native copies (the game writes into the
 *   keys), the names stay in the file. */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "main/motasglist.h"
#include "dol/avsystem.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "main/_prolog.h"
#include "main/game_c.h"
/* clang-format on */

/* ------------------------------------------------------------------------------------------------
 * File formats (big-endian; every multi-byte field is read with read_be_*)
 * --------------------------------------------------------------------------------------------- */

/* ".mal" motion assignment list: the header. Offsets are from the start of the file. */
typedef struct MalFileHeader {
    /* 0x00 */ u8 unused_00[4]; /* not used by the game */
    /* 0x04 */ u8 track_num[2];
    /* 0x06 */ u8 entry_num;
    /* 0x07 */ u8 unused_07; /* not used by the game */
    /* 0x08 */ u8 tracks[4];  /* offset of MalFileTrack[track_num] */
    /* 0x0C */ u8 chans[4];   /* offset of MalFileChan[track_num][channel_num] */
    /* 0x10 */ u8 key_num[2];
    /* 0x12 */ u8 unused_12[2]; /* not used by the game */
    /* 0x14 */ u8 keys[4];    /* offset of MalFileKey[key_num] */
    /* 0x18 */ u8 unused_18[4]; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x1C */ u8 strings[4]; /* offset of the names */
    /* 0x20 */ u8 unused_20; /* not used by the game; motasglist.c's .mal reader copies it into MotAsgList.pilot_model,
                                which rob_load_mal overwrites */
    /* 0x21 */ u8 channel_num;
    /* 0x22 */ u8 flags[2];   /* MotAsgList.flags */
    /* 0x24 */ u8 entries[4]; /* offset of MalFileEntry[entry_num] */
} MalFileHeader; /* size = 0x28 */

typedef struct MalFileTrack {
    /* 0x00 */ u8 unused_00[2]; /* not used by the game; motasglist.c's .mal reader copies it (into MotAsgTrack) */
    /* 0x02 */ u8 unused_02[2]; /* not used by the game */
    /* 0x04 */ u8 unused_04; /* as unused_00 */
    /* 0x05 */ u8 unused_05; /* as unused_00 */
    /* 0x06 */ u8 unused_06[2]; /* as unused_00 */
    /* 0x08 */ u8 unused_08[2]; /* as unused_00 */
    /* 0x0A */ u8 unused_0A[2]; /* as unused_00 */
    /* 0x0C */ u8 unused_0C[2]; /* as unused_00 */
    /* 0x0E */ u8 unused_0E[2]; /* as unused_00 */
    /* 0x10 */ u8 unused_10[4]; /* f32; as unused_00 */
    /* 0x14 */ u8 unused_14[4]; /* f32; as unused_00 */
    /* 0x18 */ u8 unused_18[4]; /* as unused_00 */
    /* 0x1C */ u8 name[4];   /* offset in the names */
    /* 0x20 */ u8 unused_20[4]; /* as unused_00 */
} MalFileTrack; /* size = 0x24 */

typedef struct MalFileEntry {
    /* 0x0 */ u8 track[2];     /* first track */
    /* 0x2 */ u8 track_num[2];
    /* 0x4 */ u8 name[4];      /* offset in the names */
} MalFileEntry; /* size = 0x8 */

typedef struct MalFileKey {
    /* 0x0 */ u8 flags[2];
    /* 0x2 */ u8 frame[2];
    /* 0x4 */ u8 value[2];
    /* 0x6 */ u8 channel;
    /* 0x7 */ u8 unused_7; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x8 */ u8 motion[4]; /* offset of the motion name in the names */
    /* 0xC */ u8 left[2];
    /* 0xE */ u8 right[2];
} MalFileKey; /* size = 0x10 */

typedef struct MalFileChan {
    /* 0x0 */ u8 unused_0; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x1 */ u8 count;
    /* 0x2 */ u8 first[2];
} MalFileChan; /* size = 0x4 */

/* ".skl" skeleton: a u16 bone count, two bytes, then per bone a SklFileBone followed by its name
 * (0-terminated, padded to a multiple of 4 with at least one 0). */
typedef struct SklFileHeader {
    /* 0x0 */ u8 bone_num[2];
    /* 0x2 */ u8 unused_2[2]; /* not used by the game (mot_model_init skips it) */
} SklFileHeader;

typedef struct SklFileBone {
    /* 0x00 */ u8 parent[2];
    /* 0x02 */ u8 flags[2];
    /* 0x04 */ u8 rest_rot[16];  /* quaternion x, y, z, w (f32) */
    /* 0x14 */ u8 rest_rot2[16]; /* quaternion */
    /* 0x24 */ u8 offset[12];    /* Vec */
    /* 0x30 */                   /* the name */
} SklFileBone;

/* ".mta" motion files: the file layout and the native form (MotNameList, MotMotion, MotMotionBone, MotChannel,
 * MotKey) are described in main/mta_file.h. */

/* Motion `index` of a motion list (on the console: the pointer game 0x41328 made of the index-th offset after the
 * names).
 * port: an index outside the list (a name that was not found: -1 as u16) gives an empty motion (no frames, no
 * bones); the console takes whatever word follows the list as the address of the motion. */
static const MotMotion* mot_mta_motion(const MotNameList* mta, u32 index) {
    static const MotMotion empty = {0};

    if (index >= (mta->count & ~MOT_NAME_LIST_RELOCATED)) {
        OSReport("mot_model_set_motion: no motion %u in a list of %u\n", index,
                 mta->count & ~MOT_NAME_LIST_RELOCATED);
        return &empty;
    }
    return &mta->motions[index];
}

/* ------------------------------------------------------------------------------------------------
 * Data
 * --------------------------------------------------------------------------------------------- */

/* 0x6710: the key of channels that have none. */
static const MotAsgKey s_mot_asg_key_none = {0};

/* ------------------------------------------------------------------------------------------------
 * Motion assignment lists
 * --------------------------------------------------------------------------------------------- */

static MotAsgKey* mot_asg_list_find_next_key(MotAsgList* mal, s32 channel);
static MotAsgKey* mot_asg_list_find_prev_key(MotAsgList* mal, s32 channel);
static void mot_asg_key_copy(MotAsgKey* dst, const MotAsgKey* src);

/* Builds the motion assignment list of a ".mal" file (the file stays in use: names). */
/* @orig main_rel 0x00041518 */
MotAsgList* mot_asg_list_create(const void* file) {
    const u8* base = file;
    const MalFileHeader* hdr = file;
    const MalFileEntry* fentry;
    const MalFileTrack* ftrack;
    const MalFileKey* fkey;
    const MalFileChan* fchan;
    MotAsgList* mal;
    MotAsgEntry* entry;
    MotAsgTrack* track;
    MotAsgChan* chans;
    s32 i;
    s32 n;

    mal = alloc_malloc(g_main_heap, sizeof(MotAsgList), "motasglist.c", 99);
    mal->pilot_model = hdr->unused_20;
    mal->flags = read_be_u16(hdr->flags) | MOT_ASG_LIST_FILE;
    mal->tracks = alloc_malloc(g_main_heap, (read_be_u16(hdr->track_num) * sizeof(MotAsgTrack) + 0x1F) & ~0x1Fu,
                               "motasglist.c", 103);
    mal->track_num = read_be_u16(hdr->track_num);
    mal->entry_cur = 0;
    mal->motions = NULL;
    mal->channel_num = hdr->channel_num;
    mal->key_num = read_be_u16(hdr->key_num);
    mal->unused_18 = read_be_u32(hdr->unused_18);
    mal->entry_num = hdr->entry_num;
    mal->entries =
        alloc_malloc(g_main_heap, (hdr->entry_num * sizeof(MotAsgEntry) + 0x1F) & ~0x1Fu, "motasglist.c", 112);
    mal->strings = (const char*)(base + read_be_u32(hdr->strings));
    mal->skl = 0;
    mal->drive_model = NULL;
    mal->entries_ext = NULL;
    mal->entry_ext_num = 0;
    mal->tracks_ext = NULL;
    mal->keys_ext = NULL;
    mal->strings_ext = NULL;
    mal->unk_48 = 0;
    mal->entries_ext_base = 0;
    mal->unused_44 = 0;
    mal->key_ext_num = 0;
    if (mal->key_num != 0) {
        /* port: the console uses the file's keys in place; natively a converted copy (freed with the list) */
        fkey = (const MalFileKey*)(base + read_be_u32(hdr->keys));
        mal->keys = alloc_malloc(g_main_heap, mal->key_num * sizeof(MotAsgKey), "motasglist.c", 0);
        for (i = 0; i < mal->key_num; i++) {
            mal->keys[i].flags = read_be_u16(fkey[i].flags);
            mal->keys[i].frame = read_be_u16(fkey[i].frame);
            mal->keys[i].value = read_be_s16(fkey[i].value);
            mal->keys[i].channel = fkey[i].channel;
            mal->keys[i].unused_7 = fkey[i].unused_7;
            mal->keys[i].motion = read_be_u32(fkey[i].motion);
            mal->keys[i].left = read_be_u16(fkey[i].left);
            mal->keys[i].right = read_be_u16(fkey[i].right);
        }
    } else {
        mal->keys = NULL;
    }
    mal->keys_prev =
        alloc_malloc(g_main_heap, (hdr->channel_num * sizeof(MotAsgKey) + 0x1F) & ~0x1Fu, "motasglist.c", 130);
    mal->keys_next =
        alloc_malloc(g_main_heap, (hdr->channel_num * sizeof(MotAsgKey) + 0x1F) & ~0x1Fu, "motasglist.c", 131);
    for (i = 0; i < hdr->channel_num; i++) {
        mot_asg_key_copy(&mal->keys_prev[i], &s_mot_asg_key_none);
        mot_asg_key_copy(&mal->keys_next[i], &s_mot_asg_key_none);
    }

    /* port: the console points the tracks at the file's channel table; natively a converted copy */
    n = read_be_u16(hdr->track_num) * hdr->channel_num;
    fchan = (const MalFileChan*)(base + read_be_u32(hdr->chans));
    chans = NULL;
    if (n != 0) {
        chans = alloc_malloc(g_main_heap, n * sizeof(MotAsgChan), "motasglist.c", 0);
        for (i = 0; i < n; i++) {
            chans[i].unused_0 = fchan[i].unused_0;
            chans[i].count = fchan[i].count;
            chans[i].first = read_be_u16(fchan[i].first);
        }
    }
    mal->port_chans = chans;

    ftrack = (const MalFileTrack*)(base + read_be_u32(hdr->tracks));
    fentry = (const MalFileEntry*)(base + read_be_u32(hdr->entries));
    for (i = 0; i < hdr->entry_num; i++) {
        entry = &mal->entries[i];
        entry->name = mal->strings + read_be_u32(fentry[i].name);
        entry->tracks = &mal->tracks[read_be_u16(fentry[i].track)];
        entry->track_num = read_be_u16(fentry[i].track_num);
        entry->track_cur = 0;
    }
    for (i = 0; i < read_be_u16(hdr->track_num); i++) {
        track = &mal->tracks[i];
        track->unused_00 = read_be_u16(ftrack[i].unused_00);
        track->unused_04 = ftrack[i].unused_04;
        track->unused_05 = ftrack[i].unused_05;
        track->unused_06 = read_be_u16(ftrack[i].unused_06);
        track->unused_08 = read_be_u16(ftrack[i].unused_08);
        track->unused_0A = read_be_u16(ftrack[i].unused_0A);
        track->unused_0C = read_be_u16(ftrack[i].unused_0C);
        track->unused_0E = read_be_u16(ftrack[i].unused_0E);
        track->unused_14 = read_be_f32(ftrack[i].unused_10);
        track->unused_18 = read_be_f32(ftrack[i].unused_14);
        track->name = read_be_u32(ftrack[i].name);
        track->unused_20 = read_be_u32(ftrack[i].unused_18);
        track->unused_24 = read_be_u32(ftrack[i].unused_20);
        track->unused_10 = 0;
        track->next = NULL;
        track->unused_2C = 0;
        track->chans = chans != NULL ? &chans[i * hdr->channel_num] : NULL; /* NULL: no channels */
    }
    return mal;
}

/* Frees the extension tables and the per-channel keys of a list (written out inline in 0x41850). */
static inline void mot_asg_list_free_work(MotAsgList* mal) {
    if (mal->entries_ext != NULL) {
        alloc_free(g_main_heap, mal->entries_ext, "motasglist.c", 267);
    }
    if (mal->tracks_ext != NULL) {
        alloc_free(g_main_heap, mal->tracks_ext, "motasglist.c", 268);
    }
    if (mal->keys_prev != NULL) {
        alloc_free(g_main_heap, mal->keys_prev, "motasglist.c", 269);
    }
    if (mal->keys_next != NULL) {
        alloc_free(g_main_heap, mal->keys_next, "motasglist.c", 270);
    }
    mal->entries_ext = NULL;
    mal->entry_ext_num = 0;
    mal->tracks_ext = NULL;
    mal->keys_ext = NULL;
    mal->strings_ext = NULL;
    mal->unk_48 = 0;
    mal->entries_ext_base = 0;
}

/* Frees a motion assignment list (and its model unless MOT_ASG_LIST_MODEL_REF). */
/* @orig main_rel 0x00041850 */
void mot_asg_list_destroy(MotAsgList* mal) {
    MotAsgTrack* track;
    MotAsgTrack* next;
    s32 i;

    if (mal->flags & MOT_ASG_LIST_ARRAY) {
        if (!(mal->flags & MOT_ASG_LIST_FILE)) {
            for (i = 0; i < mal->track_num; i++) {
                if (mal->tracks[i].chans != NULL) {
                    alloc_free(g_main_heap, mal->tracks[i].chans, "motasglist.c", 291);
                }
            }
            if (mal->strings != NULL) {
                alloc_free(g_main_heap, (void*)mal->strings, "motasglist.c", 293);
            }
            if (mal->keys != NULL) {
                alloc_free(g_main_heap, mal->keys, "motasglist.c", 294);
            }
        } else if (mal->keys != NULL) {
            /* port: the native copy of the file's keys (mot_asg_list_create) */
            alloc_free(g_main_heap, mal->keys, "motasglist.c", 0);
        }
        alloc_free(g_main_heap, mal->tracks, "motasglist.c", 296);
    } else {
        track = mal->tracks;
        while (track != NULL) {
            next = track->next;
            if (track->chans != NULL) {
                alloc_free(g_main_heap, track->chans, "motasglist.c", 302);
            }
            alloc_free(g_main_heap, track, "motasglist.c", 303);
            track = next;
        }
        if (mal->keys != NULL) {
            alloc_free(g_main_heap, mal->keys, "motasglist.c", 305);
        }
    }
    if (mal->entries != NULL) {
        alloc_free(g_main_heap, mal->entries, "motasglist.c", 307);
    }
    mot_asg_list_free_work(mal);
    if (mal->drive_model != NULL && !(mal->flags & MOT_ASG_LIST_MODEL_REF)) {
        alloc_free(g_main_heap, mal->drive_model, "motasglist.c", 311);
    }
    if (mal->port_chans != NULL) {
        /* port: the native copy of the file's channel table (mot_asg_list_create) */
        alloc_free(g_main_heap, mal->port_chans, "motasglist.c", 0);
    }
    alloc_free(g_main_heap, mal, "motasglist.c", 312);
}

/* Track `track` of entry `entry`. */
/* @orig main_rel 0x00041B18 */
MotAsgTrack* mot_asg_list_get_track(MotAsgList* mal, s32 entry, s32 track) {
    MotAsgEntry* e = mot_asg_list_get_entry(mal, entry);
    MotAsgTrack* t;
    s32 i;

    if (mal->flags & MOT_ASG_LIST_ARRAY) {
        return &e->tracks[track];
    }
    t = e->tracks;
    for (i = 0; i < track; i++) {
        t = t->next;
    }
    return t;
}

/* Entry number `entry`: entries[entry] while it is below entry_num, then the extension entries.
 * port: when there are no extension entries the original falls off its end and returns `mal` itself;
 * natively NULL. */
/* @orig main_rel 0x00041BDC */
MotAsgEntry* mot_asg_list_get_entry(MotAsgList* mal, s32 entry) {
    if (entry < mal->entry_num) {
        return &mal->entries[entry];
    }
    if (mal->entries_ext != NULL) {
        return &mal->entries_ext[entry - mal->entries_ext_base];
    }
    return NULL;
}

/* Gives the list the motion names of the driving model and finds the motion of every track by its name
 * (motion 0 when the name is not in the list). */
/* @orig main_rel 0x00041C18 */
void mot_asg_list_set_motions(MotAsgList* mal, const MotNameList* motions) {
    MotAsgTrack* track;
    s32 i;

    mal->motions = motions;
    mot_name_list_relocate((MotNameList*)motions);
    if (mal->flags & MOT_ASG_LIST_FILE) {
        for (i = 0; i < mal->track_num; i++) {
            track = &mal->tracks[i];
            track->motion = (u16)mot_name_list_find(motions, mal->strings + track->name);
            if (track->motion == 0xFFFF) {
                track->motion = 0;
            }
        }
    }
}

/* Poses the driving model, then takes for every channel the keys around its frame in the current track
 * (a key flagged 0x4 in keys_prev stays). */
/* @orig main_rel 0x00041CB8 */
void mot_asg_list_update(MotAsgList* mal) {
    const MotAsgKey* next;
    const MotAsgKey* prev;
    MotAsgKey* prev_slot;
    MotAsgKey* next_slot;
    s32 i;

    mot_model_update(mal->drive_model);
    /* port: the original then looks up the current entry and (only for linked-list tracks) walks to its current
     * track without using either (dead reads, no side effects); left out, since natively the entry lookup can be
     * NULL (see 0x41BDC) and the original does not touch the entry at all for track arrays */
    for (i = 0; i < mal->channel_num; i++) {
        next = mot_asg_list_find_next_key(mal, i);
        prev_slot = &mal->keys_prev[i];
        next_slot = &mal->keys_next[i];
        if (next != NULL) {
            prev = mot_asg_list_find_prev_key(mal, i);
        } else {
            next = &s_mot_asg_key_none;
            prev = &s_mot_asg_key_none;
        }
        if (!(prev_slot->flags & 4)) {
            mot_asg_key_copy(prev_slot, prev);
        }
        mot_asg_key_copy(next_slot, next);
    }
}

/* Reports channel `channel`: the motions of its two keys and the position of the driving frame between
 * them; when both keys have the same motion, the frame value interpolated between the keys. */
/* @orig main_rel 0x00041E34 */
void mot_asg_list_get_state(MotAsgList* mal, s32 channel, MotAsgState* state) {
    MotAsgKey* prev = &mal->keys_prev[channel];
    MotAsgKey* next = &mal->keys_next[channel];
    f32 len;
    f32 a;
    f32 b;

    state->motion_prev = (u16)prev->motion;
    state->motion = (u16)next->motion;
    len = (f32)(next->frame - prev->frame);
    if (len == 0.0f) {
        len = 1.0f;
    }
    state->t = (mal->drive_model->frame - (f32)prev->frame) / len;
    if (state->motion_prev == state->motion) {
        a = (f32)prev->value;
        b = (f32)next->value;
        state->t = a + state->t * (b - a);
        state->t = state->t / 10000.0f;
    }
    state->flags = next->flags;
}

/* Replaces the motion name of every key of channel `channel` by resolve(arg, name) (rob.c finds the
 * motion in the motion file of the slot that follows the channel). */
/* @orig main_rel 0x00041F58 */
void mot_asg_list_resolve_motions(MotAsgList* mal, s32 channel, s32 (*resolve)(void* arg, const char* name), void* arg) {
    MotAsgKey* key;
    s32 i;

    for (i = 0; i < mal->key_num; i++) {
        key = &mal->keys[i];
        if (key->channel == channel) {
            key->motion = (u16)resolve(arg, mal->strings + key->motion);
        }
    }
    for (i = 0; i < mal->key_ext_num; i++) {
        key = &mal->keys_ext[i];
        if (key->channel == channel) {
            key->motion = (u16)resolve(arg, mal->strings_ext + key->motion);
        }
    }
}

/* The current track of the list (written out inline in 0x42044 and 0x42254). */
static inline MotAsgTrack* mot_asg_list_current_track(MotAsgList* mal) {
    MotAsgEntry* entry = mot_asg_list_get_entry(mal, mal->entry_cur);

    return mot_asg_list_get_track(mal, mal->entry_cur, entry->track_cur);
}

/* Key tree search: the key with the lowest frame above `frame`, else the first key (written out inline
 * in 0x42044 and 0x42254). */
static inline u16 mot_asg_keys_find_after(const MotAsgKey* keys, u16 root, u16 frame) {
    u16 best = 0xFFFF;
    u16 n = root;
    const MotAsgKey* key;

    do {
        key = &keys[n];
        if (frame < key->frame) {
            best = n;
            n = key->left;
        } else {
            n = key->right;
        }
    } while (n != 0xFFFF);
    if (best == 0xFFFF) {
        best = root;
        while (keys[best].left != 0xFFFF) {
            best = keys[best].left;
        }
    }
    return best;
}

/* The key of channel `channel` after the driving frame (wrapping to the first; NULL when the channel has
 * none). */
/* @orig main_rel 0x00042044 */
static MotAsgKey* mot_asg_list_find_next_key(MotAsgList* mal, s32 channel) {
    MotAsgTrack* track = mot_asg_list_current_track(mal);
    MotAsgChan* chan = &track->chans[channel];
    u16 frame = (u16)(s32)mal->drive_model->frame;
    MotAsgKey* keys = mal->entry_cur < mal->entry_num ? mal->keys : mal->keys_ext;
    MotAsgKey* k;
    s32 i;

    if (chan->count == 0 && keys == NULL) {
        return NULL;
    }
    if (mal->flags & MOT_ASG_LIST_FILE) {
        if (chan->count == 0) {
            return NULL;
        }
        k = &keys[chan->first];
        for (i = 0; i < chan->count; i++) {
            if (frame < k[i].frame) {
                break;
            }
        }
        if (i == chan->count) {
            i = 0;
        }
        return &k[i];
    }
    return &keys[mot_asg_keys_find_after(keys, chan->first, frame)];
}

/* The key of channel `channel` at or before the driving frame (wrapping to the last). In a key tree the
 * search is the same as 0x42044's. */
/* @orig main_rel 0x00042254 */
static MotAsgKey* mot_asg_list_find_prev_key(MotAsgList* mal, s32 channel) {
    MotAsgTrack* track = mot_asg_list_current_track(mal);
    MotAsgChan* chan = &track->chans[channel];
    u16 frame = (u16)(s32)mal->drive_model->frame;
    MotAsgKey* keys = mal->entry_cur < mal->entry_num ? mal->keys : mal->keys_ext;
    MotAsgKey* k;
    s32 i;

    if (chan->count == 0 && keys == NULL) {
        return NULL;
    }
    if (mal->flags & MOT_ASG_LIST_FILE) {
        k = &keys[chan->first];
        for (i = 0; i < chan->count; i++) {
            if (frame < k[i].frame) {
                break;
            }
        }
        if (i == 0) {
            i = chan->count;
        }
        return &k[i - 1];
    }
    return &keys[mot_asg_keys_find_after(keys, chan->first, frame)];
}

/* Copies a key's flags, motion, frame and value (not its channel or tree links). Callers: mot_asg_list_create
 * (keys_prev / keys_next set to s_mot_asg_key_none), mot_asg_list_update. */
/* @orig main_rel 0x00042458 */
static void mot_asg_key_copy(MotAsgKey* dst, const MotAsgKey* src) {
    dst->flags = src->flags;
    dst->motion = src->motion;
    dst->frame = src->frame;
    dst->value = src->value;
}

/* ------------------------------------------------------------------------------------------------
 * Skeleton-animated models
 * --------------------------------------------------------------------------------------------- */

static void mot_model_advance(MotModel* mot);
static BOOL mot_ik_chain_has_rot_keys(MotBone* bones, MotBone* bone);
static void mot_play_init(MotPlay* play);
static void mot_play_advance(MotPlay* play, f32 step);
static void mot_play_copy(MotPlay* dst, const MotPlay* src);
static void mot_model_finish_pose(MotModel* mot);
static void mot_bone_pose(MotModel* mot, MotBone* bone, BOOL prev);
static void mot_bone_pose_between(MotModel* mot, MotBone* bone, u16 frame_a, u16 frame_b, f32 t);
static BOOL mot_bone_eval_keys(Vec* out, const MotBone* bone, u16 ch, f32 frame);
static void mot_bone_solve_ik(MotModel* mot, MotBone* bone);

/* A quaternion of a ".skl" file. */
static inline void mot_read_quat(Quaternion* q, const u8* p) {
    q->x = read_be_f32(p + 0);
    q->y = read_be_f32(p + 4);
    q->z = read_be_f32(p + 8);
    q->w = read_be_f32(p + 12);
}

/* Sets up a skeleton-animated model from a ".skl" skeleton file: its bones are `bones` (as many as the file
 * has); no motion file yet, the playback is reset and the first motion change does not blend
 * (MOT_MODEL_FRESH). The bone names point into the file. */
/* @orig main_rel 0x0004247C */
void mot_model_init(MotModel* mot, MotBone* bones, const void* skl) {
    const u8* p;
    const SklFileBone* fbone;
    MotBone* bone;
    Quaternion q;
    size_t len;
    u32 i;

    mot->speed = 1.0f;
    mot->bone_num = read_be_u16(((const SklFileHeader*)skl)->bone_num);
    mot->bones = bones;
    mot->scale.x = 1.0f;
    mot->scale.y = 1.0f;
    mot->scale.z = 1.0f;
    mot->motions = NULL;
    mot->state = MOT_MODEL_FRESH;
    mot->blend_step = 0.0f;
    mot->blend_length = 0.0f;
    mot->root_pos.x = 0.0f;
    mot->root_pos.y = 0.0f;
    mot->root_pos.z = 0.0f;
    mot->blend_root.x = 0.0f;
    mot->blend_root.y = 0.0f;
    mot->blend_root.z = 0.0f;
    mot_play_init(&mot->play);
    mot_play_init(&mot->play_prev);

    p = (const u8*)skl + sizeof(SklFileHeader);
    for (i = 0; i < mot->bone_num; i++) {
        fbone = (const SklFileBone*)p;
        bone = &mot->bones[i];
        bone->parent = read_be_u16(fbone->parent);
        bone->flags = read_be_u16(fbone->flags);
        /* port: the console builds the matrices from the file's quaternions in place */
        mot_read_quat(&q, fbone->rest_rot);
        mathutil_mtxA_from_quat(&q);
        mathutil_mtxA_to_mtx(bone->rest_mtx);
        mot_read_quat(&q, fbone->rest_rot2);
        mathutil_mtxA_from_quat(&q);
        mathutil_mtxA_to_mtx(bone->rest_rot_mtx);
        bone->offset.x = read_be_f32(fbone->offset + 0);
        bone->offset.y = read_be_f32(fbone->offset + 4);
        bone->offset.z = read_be_f32(fbone->offset + 8);
        bone->length = mathutil_sqrt(ppc_len2(bone->offset.x, bone->offset.y, bone->offset.z));
        bone->offset_base = bone->offset;
        bone->length_scale = 1.0f;
        p += sizeof(SklFileBone);
        bone->name = (const char*)p;
        bone->mirror = NULL;
        bone->scale.x = 1.0f;
        bone->scale.y = 1.0f;
        bone->scale.z = 1.0f;
        mathutil_mtx_from_identity(bone->mtx);
        /* the name, 0-terminated and padded to a multiple of 4 (at least one 0) */
        len = strlen(bone->name);
        p += len + (3 - (len & 3)) + 1;
    }
}

/* Gives the model a mirror table (one entry per bone, used while MOT_MODEL_MIRROR is set). */
/* @orig main_rel 0x000426AC */
void mot_model_set_mirror(MotModel* mot, const MotMirror* mirror) {
    s32 i;

    mot->mirror = mirror;
    for (i = 0; i < mot->bone_num; i++) {
        mot->bones[i].mirror = &mirror[i];
    }
}

/* Gives the model its ".mta" motion list (the name list is relocated on first use). */
/* @orig main_rel 0x000426E4 */
void mot_model_set_motions(MotModel* mot, const MotNameList* mta) {
    mot->motions = mta;
    mot_name_list_relocate((MotNameList*)mta);
}

/* Starts motion `index` of the model's motion file without blending: the frames `range` names (NULL: the
 * whole motion; its last frame only when not above the current end), every bone takes the key channels of
 * the motion (bones beyond the motion's bone count keep their old channels), and an IK chain end whose chain
 * the motion rotates itself turns its IK off (MOT_BONE_IK_OFF). */
/* @orig main_rel 0x0004270C */
void mot_model_set_motion(MotModel* mot, const MotRange* range, u16 index) {
    const MotMotion* motion = mot_mta_motion(mot->motions, index);
    const MotMotionBone* mbone;
    const MotChannel* chan;
    MotBone* bone;
    u16 frame_num = motion->frame_num;
    u32 bone_num;
    u32 i;
    s32 grp;
    s32 j;
    s32 ch;
    u16 mask;

    mot->blend_step = 0.0f;
    mot->blend_length = 0.0f;
    mot->state &= MOT_MODEL_MIRROR | MOT_MODEL_BASE_POSE | MOT_MODEL_FRESH | MOT_MODEL_BLEND_LOCAL;
    mot->blend_root.x = 0.0f;
    mot->blend_root.y = 0.0f;
    mot->blend_root.z = 0.0f;
    if (range != NULL) {
        if (mot->play.end < range->end) {
            mot->play.end = frame_num;
        } else {
            mot->play.end = range->end;
        }
        mot->play.start = range->start;
        mot->play.loop = range->loop;
        mot->play.loops = 0;
    } else {
        mot->play.end = frame_num;
        mot->play.start = 0;
        mot->play.loop = 0;
        mot->play.loops = 0;
    }
    mot->play.flags = 0;
    mot->play.length = (f32)frame_num;
    mot->play.frame = (f32)mot->play.start;

    bone_num = motion->bone_num;
    if (mot->bone_num < bone_num) {
        bone_num = mot->bone_num;
    }
    /* port: the console walks the bones and channels in the file with a running pointer; natively they are the
     * motion's arrays (main/mta_file.h), one channel per mask bit in the same order */
    for (i = 0; i < bone_num; i++) {
        bone = &mot->bones[i];
        mbone = &motion->bones[i];
        mask = mbone->mask;
        chan = mbone->chans;
        /* scale x, y, z; rotation x, y, z; translation x, y, z (the previous motion's channels stay) */
        for (grp = MOT_CH_SCALE; grp <= MOT_CH_POS; grp += MOT_CH_ROT - MOT_CH_SCALE) {
            for (j = 0; j < 3; j++) {
                ch = grp + j;
                if (mask & 1) {
                    bone->key_num[ch] = chan->key_num;
                    bone->keys[ch] = chan->keys;
                    chan++;
                } else {
                    bone->key_num[ch] = 0;
                    bone->keys[ch] = NULL;
                }
                bone->key_cur[ch] = 0;
                mask >>= 1;
            }
        }
    }

    for (i = 0; i < mot->bone_num; i++) {
        bone = &mot->bones[i];
        if ((bone->flags & MOT_BONE_IK) && bone->key_num[MOT_CH_POS + 0] == 0 && bone->key_num[MOT_CH_POS + 1] == 0 &&
            bone->key_num[MOT_CH_POS + 2] == 0 && mot_ik_chain_has_rot_keys(mot->bones, bone)) {
            bone->flags |= MOT_BONE_IK_OFF;
        }
    }
}

/* Saves the current pose of every bone: the pose a blended motion change starts from (written out inline in
 * 0x42AD0 and 0x42E74). */
static inline void mot_model_save_pose(MotModel* mot) {
    MotBone* bone;
    s32 i;

    for (i = 0; i < mot->bone_num; i++) {
        bone = &mot->bones[i];
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_to_quat(&bone->saved_rot);
        bone->saved_scale = bone->scale;
        bone->saved_pos = bone->pos;
    }
}

/* Changes to motion `index` (see 0x4270C) blending over `frames` frames (MOT_BLEND_*): from the current pose,
 * or with MOT_BLEND_CROSSFADE from the old motion, which keeps playing (its channels move to the previous
 * motion's ones) at a speed scaled to the length of the new one. Without frames, or before the model has been
 * posed once, the motion changes without blending. */
/* @orig main_rel 0x00042AD0 */
void mot_model_blend_motion(MotModel* mot, const MotRange* range, u16 index, u16 frames, u16 flags) {
    MotBone* bone;
    f32 start;
    f32 old_len;
    f32 phase;
    f32 new_len;
    u16 crossfade;
    s32 i;
    s32 j;

    if (frames == 0 || (mot->state & MOT_MODEL_FRESH)) {
        mot_model_set_motion(mot, range, index);
        return;
    }
    /* phase: where the old motion's frame stands in its start..end span, as a fraction (MOT_BLEND_KEEP_PHASE). */
    start = (f32)mot->play.start;
    old_len = (f32)mot->play.end - start;
    phase = (mot->play.frame - start) / old_len;
    mot_play_copy(&mot->play_prev, &mot->play);
    crossfade = flags & MOT_BLEND_CROSSFADE;
    /* Crossfade: each bone's channels (key counts, key pointers, current keys) are copied to its previous-motion
     * channels; otherwise the current pose is saved (mot_model_save_pose). */
    if (crossfade) {
        for (i = 0; i < mot->bone_num; i++) {
            bone = &mot->bones[i];
            for (j = 0; j < 3; j++) {
                bone->key_num[MOT_CH_SCALE + MOT_CH_PREV + j] = bone->key_num[MOT_CH_SCALE + j];
                bone->key_num[MOT_CH_ROT + MOT_CH_PREV + j] = bone->key_num[MOT_CH_ROT + j];
                bone->key_num[MOT_CH_POS + MOT_CH_PREV + j] = bone->key_num[MOT_CH_POS + j];
                bone->keys[MOT_CH_SCALE + MOT_CH_PREV + j] = bone->keys[MOT_CH_SCALE + j];
                bone->keys[MOT_CH_ROT + MOT_CH_PREV + j] = bone->keys[MOT_CH_ROT + j];
                bone->keys[MOT_CH_POS + MOT_CH_PREV + j] = bone->keys[MOT_CH_POS + j];
                bone->key_cur[MOT_CH_SCALE + MOT_CH_PREV + j] = bone->key_cur[MOT_CH_SCALE + j];
                bone->key_cur[MOT_CH_ROT + MOT_CH_PREV + j] = bone->key_cur[MOT_CH_ROT + j];
                bone->key_cur[MOT_CH_POS + MOT_CH_PREV + j] = bone->key_cur[MOT_CH_POS + j];
            }
        }
    } else {
        mot_model_save_pose(mot);
    }
    mot_model_set_motion(mot, range, index);
    new_len = (f32)(mot->play.end - mot->play.start);
    if (crossfade) {
        mot->state |= MOT_MODEL_BLEND;
        mot->play_prev.speed *= old_len / new_len;
    }
    if (flags & MOT_BLEND_EASE) {
        mot->state |= MOT_MODEL_BLEND_EASE;
    }
    if (flags & MOT_BLEND_EASE2) {
        mot->state |= MOT_MODEL_BLEND_EASE2;
    }
    if (flags & MOT_BLEND_LOCAL) {
        mot->state |= MOT_MODEL_BLEND_LOCAL;
    }
    if (flags & MOT_BLEND_KEEP_PHASE) {
        mot->play.frame = (f32)mot->play.start + new_len * phase;
    }
    if (flags & MOT_BLEND_KEEP_ROOT_X) {
        mot->state |= MOT_MODEL_KEEP_ROOT_X;
    }
    if (flags & MOT_BLEND_KEEP_ROOT_Y) {
        mot->state |= MOT_MODEL_KEEP_ROOT_Y;
    }
    if (flags & MOT_BLEND_KEEP_ROOT_Z) {
        mot->state |= MOT_MODEL_KEEP_ROOT_Z;
    }
    /* blend_length = frames; blend_root = the translation of bone 0's matrix. */
    mot->blend_length = (f32)frames;
    mot->blend_root.x = mot->bones[0].mtx[0][3];
    mot->blend_root.y = mot->bones[0].mtx[1][3];
    mot->blend_root.z = mot->bones[0].mtx[2][3];
}

/* Poses the model at the current frame of its motion (while cross-fading, the old motion first: that pose is
 * the one the blending starts from), applies the blending (0x433E0) and advances the playback unless
 * MOT_MODEL_NO_ADVANCE. MOT_MODEL_STOPPED tells whether the motion reached its end. */
/* @orig main_rel 0x00042E74 */
void mot_model_update(MotModel* mot) {
    s32 i;

    mathutil_mtxA_push();
    if (mot->state & MOT_MODEL_BLEND) {
        for (i = 0; i < mot->bone_num; i++) {
            mot_bone_pose(mot, &mot->bones[i], TRUE);
        }
        mot_model_save_pose(mot);
    }
    for (i = 0; i < mot->bone_num; i++) {
        mot_bone_pose(mot, &mot->bones[i], FALSE);
    }
    mot->root_pos.x = mot->bones[0].mtx[0][3];
    mot->root_pos.y = mot->bones[0].mtx[1][3];
    mot->root_pos.z = mot->bones[0].mtx[2][3];
    mot_model_finish_pose(mot);
    mathutil_mtxA_pop();
    if (!(mot->state & MOT_MODEL_NO_ADVANCE)) {
        mot_model_advance(mot);
    }
    if (mot->play.flags & MOT_PLAY_STOPPED) {
        mot->state |= MOT_MODEL_STOPPED;
    } else {
        mot->state &= ~MOT_MODEL_STOPPED;
    }
    mot->state &= ~MOT_MODEL_FRESH;
}

/* Advances the playback by one step of the model's speed (while cross-fading, the old motion's as well). */
/* @orig main_rel 0x0004300C */
static void mot_model_advance(MotModel* mot) {
    mot_play_advance(&mot->play, mot->speed);
    if (mot->state & MOT_MODEL_BLEND) {
        mot_play_advance(&mot->play_prev, mot->speed);
    }
}

/* Poses the model between frames `frame_a` and `frame_b` of its motion (t = 0..1) without advancing it (rob.c
 * poses face and eye motions this way). */
/* @orig main_rel 0x00043058 */
void mot_model_pose_between(MotModel* mot, u16 frame_a, u16 frame_b, f32 t) {
    s32 i;

    mathutil_mtxA_push();
    for (i = 0; i < mot->bone_num; i++) {
        mot_bone_pose_between(mot, &mot->bones[i], frame_a, frame_b, t);
    }
    mot->root_pos.x = mot->bones[0].mtx[0][3];
    mot->root_pos.y = mot->bones[0].mtx[1][3];
    mot->root_pos.z = mot->bones[0].mtx[2][3];
    mot_model_finish_pose(mot);
    mathutil_mtxA_pop();
    mot->state &= ~MOT_MODEL_FRESH;
}

/* Turns bone `bone_index` of a posed model so that its X axis points along `target` (model space) minus the
 * bone's Z axis (rob.c: the head looking at a point).
 * port: the original subtracts the Z axis column of the bone's matrix (mtx[i][2]), not its position
 * (mtx[i][3]); kept as it is. */
/* @orig main_rel 0x00043120 */
void mot_model_bone_turn_to(MotModel* mot, u16 bone_index, const Vec* target) {
    MotBone* bone = &mot->bones[bone_index];
    Vec dir;

    mathutil_mtxA_push();
    dir.x = target->x - bone->mtx[0][2];
    dir.y = target->y - bone->mtx[1][2];
    dir.z = target->z - bone->mtx[2][2];
    mathutil_vec_normalize_len(&dir);
    mathutil_mtxA_from_mtx(bone->mtx);
    mot_mtxA_turn_x_to(&dir);
    mathutil_mtxA_to_mtx(bone->mtx);
    mathutil_mtxA_pop();
}

/* Whether one of the (up to two) bones between `bone` and the start of its IK chain (MOT_BONE_IK_ROOT) has
 * rotation keys in the current motion. */
/* @orig main_rel 0x000431B8 */
static BOOL mot_ik_chain_has_rot_keys(MotBone* bones, MotBone* bone) {
    MotBone* b = &bones[bone->parent];
    s32 n = 0;

    while (!(b->flags & MOT_BONE_IK_ROOT)) {
        if (n == 2) {
            break;
        }
        /* port: the original also stops when b->parent == -1, a test a u16 never passes (left out) */
        n++;
        if (b->key_num[MOT_CH_ROT + 0] != 0 || b->key_num[MOT_CH_ROT + 1] != 0 || b->key_num[MOT_CH_ROT + 2] != 0) {
            return TRUE;
        }
        b = &bones[b->parent];
    }
    return FALSE;
}

/* Resets a playback: no motion, speed 1. */
/* @orig main_rel 0x0004322C */
static void mot_play_init(MotPlay* play) {
    play->flags = 0;
    play->speed = 1.0f;
    play->frame = 0.0f;
    play->length = 0.0f;
    play->start = 0;
    play->end = 0;
    play->loop = 0;
}

/* Advances a playback by `step` times its speed. Past the last frame (or before the first one when playing
 * backwards) it stops there with MOT_PLAY_ONCE, otherwise it goes back by the distance from the loop frame
 * (which becomes the first frame), counts the loop and sets MOT_PLAY_LOOPED. */
/* @orig main_rel 0x00043264 */
static void mot_play_advance(MotPlay* play, f32 step) {
    f32 delta;
    f32 end;
    f32 start;
    f32 loop;

    if (play->flags & MOT_PLAY_STOPPED) {
        return;
    }
    delta = step * play->speed;
    play->flags &= ~MOT_PLAY_LOOPED;
    end = (f32)play->end;
    play->frame = play->frame + delta;
    start = (f32)play->start;
    if (play->frame > end) {
        if (play->flags & MOT_PLAY_ONCE) {
            play->frame = end;
            play->flags |= MOT_PLAY_STOPPED;
        } else {
            loop = (f32)play->loop;
            play->start = (u16)(s32)loop;
            play->frame = play->frame - ((end + delta) - loop);
            play->loops++;
            play->flags |= MOT_PLAY_LOOPED;
        }
    } else if (play->frame < start) {
        if (play->flags & MOT_PLAY_ONCE) {
            play->frame = start;
            play->flags |= MOT_PLAY_STOPPED;
        } else {
            play->frame = play->frame + ((end - delta) - start);
            play->start = play->loop;
            play->loops++;
            play->flags |= MOT_PLAY_LOOPED;
        }
    }
}

/* Copies a playback (not its loop count). */
/* @orig main_rel 0x000433A4 */
static void mot_play_copy(MotPlay* dst, const MotPlay* src) {
    dst->flags = src->flags;
    dst->frame = src->frame;
    dst->length = src->length;
    dst->speed = src->speed;
    dst->start = src->start;
    dst->loop = src->loop;
    dst->end = src->end;
}

/* Sets the translation column of matrix A (stores to the mathutil block). */
static inline void mot_mtxA_set_translate(const Vec* v) {
    MtxPtr m = mathutil_scratch()->mtxa;

    m[0][3] = v->x;
    m[1][3] = v->y;
    m[2][3] = v->z;
}

/* Finishes a pose: steps the blending of a motion change (weight blend_step / blend_length, eased with a sine under
 * MOT_MODEL_BLEND_EASE / _EASE2; at the end the blending stops), places every bone (bone 0 at the root
 * position scaled by the model's scale, blended from blend_root on the axes not kept; the others by the
 * parent bone's matrix, identity without one), multiplies the scales by the model's scale and, while
 * blending, slerps every rotation from the saved pose (MOT_MODEL_BLEND_LOCAL: relative to the parent bone,
 * except for bone 0 and the bones whose parent is bone 0 or none). */
/* @orig main_rel 0x000433E0 */
static void mot_model_finish_pose(MotModel* mot) {
    MotBone* bones;
    MotBone* bone;
    MotBone* parent;
    MtxPtr a = mathutil_scratch()->mtxa;
    Quaternion q_from;
    Quaternion q;
    Mtx m;
    Vec pos;
    Vec tmp;
    f32 w;
    f32 s;
    f32 x;
    s32 i;

    /* The blend weight w (1 once the blending has ended); blend_step counts up by one per call while it lasts. */
    if (mot->blend_step < mot->blend_length) {
        w = mot->blend_step / mot->blend_length;
        if (mot->state & (MOT_MODEL_BLEND_EASE | MOT_MODEL_BLEND_EASE2)) {
            w = mathutil_sin((s16)(s32)(182.04445f * (90.0f * w)));
            if (mot->state & MOT_MODEL_BLEND_EASE2) {
                w = w * w;
            }
        }
        mot->blend_step = mot->blend_step + 1.0f;
    } else {
        mot->blend_step = 0.0f;
        mot->blend_length = 0.0f;
        w = 1.0f;
        mot->state &= ~MOT_MODEL_BLEND;
    }

    /* Per bone: its position pos (bone 0: from the root position), its scale and rotation, then bone->mtx. */
    bones = mot->bones;
    bone = bones;
    for (i = 0; i < mot->bone_num; i++, bone++) {
        parent = NULL;
        if (i == 0) {
            pos.x = mot->root_pos.x * mot->scale.x;
            pos.y = mot->root_pos.y * mot->scale.y;
            pos.z = mot->root_pos.z * mot->scale.z;
            if (!(mot->state & MOT_MODEL_KEEP_ROOT_X)) {
                pos.x = mot->blend_root.x + w * (pos.x - mot->blend_root.x);
            }
            if (!(mot->state & MOT_MODEL_KEEP_ROOT_Y)) {
                pos.y = mot->blend_root.y + w * (pos.y - mot->blend_root.y);
            }
            if (!(mot->state & MOT_MODEL_KEEP_ROOT_Z)) {
                pos.z = mot->blend_root.z + w * (pos.z - mot->blend_root.z);
            }
        } else {
            if (bone->parent == 0xFFFF) {
                mathutil_mtxA_from_identity();
            } else {
                parent = &bones[bone->parent];
                mathutil_mtxA_from_mtx(parent->mtx);
            }
            if (bone->flags & (MOT_BONE_IK | MOT_BONE_ALONG_X)) {
                x = bone->length * mot->scale.x;
                pos.y = 0.0f;
                pos.x = x;
                pos.z = 0.0f;
                if (mot->state & MOT_MODEL_BASE_POSE) {
                    pos.x = x * bone->length_scale;
                }
            } else {
                if (mot->state & MOT_MODEL_BASE_POSE) {
                    tmp = bone->offset_base;
                } else {
                    tmp = bone->pos;
                }
                pos = tmp;
                if (w < 1.0f && (bone->flags & MOT_BONE_BLEND_POS)) {
                    s = bone->saved_pos.x * (bone->saved_scale.x / bone->scale.x);
                    pos.x = s + w * (pos.x - s);
                    s = bone->saved_pos.y * (bone->saved_scale.y / bone->scale.y);
                    pos.y = s + w * (pos.y - s);
                    s = bone->saved_pos.z * (bone->saved_scale.z / bone->scale.z);
                    pos.z = s + w * (pos.z - s);
                }
            }
            mathutil_mtxA_tf_point(&pos, &pos);
        }

        /* The scale times the model's scale; while w < 1 the rotation is slerped from the saved pose (below). */
        bone->scale.x = bone->scale.x * mot->scale.x;
        bone->scale.y = bone->scale.y * mot->scale.y;
        bone->scale.z = bone->scale.z * mot->scale.z;
        if (w < 1.0f) {
            if ((mot->state & MOT_MODEL_BLEND_LOCAL) && parent != NULL && bone->parent != 0) {
                /* the saved rotation relative to the saved parent ... */
                mathutil_mtxA_from_quat(&bone->saved_rot);
                mathutil_mtxA_to_mtx(m);
                mathutil_mtxA_from_quat(&parent->saved_rot);
                mathutil_mtxA_invert();
                mathutil_mtxA_mult_right(m);
                mathutil_mtxA_to_quat(&q_from);
                /* ... and the posed one relative to the posed parent */
                mathutil_mtxA_from_mtx(parent->mtx);
                a[0][3] = 0.0f;
                a[1][3] = 0.0f;
                a[2][3] = 0.0f;
                mathutil_mtxA_invert();
                mathutil_mtxA_mult_right(bone->mtx);
                a[0][3] = 0.0f;
                a[1][3] = 0.0f;
                a[2][3] = 0.0f;
                mathutil_mtxA_to_quat(&q);
                mathutil_quat_normalize(&q);
                mathutil_quat_normalize(&q_from);
                mathutil_quat_slerp(&q, &q_from, &q, w);
                mathutil_quat_normalize(&q);
                mathutil_mtxA_from_quat(&q);
                mathutil_mtxA_to_mtx(m);
                mathutil_mtxA_from_mtx(parent->mtx);
                a[0][3] = 0.0f;
                a[1][3] = 0.0f;
                a[2][3] = 0.0f;
                mathutil_mtxA_mult_right(m);
            } else {
                mathutil_mtxA_from_mtx(bone->mtx);
                mathutil_mtxA_to_quat(&q);
                mathutil_quat_slerp(&q, &bone->saved_rot, &q, w);
                mathutil_mtxA_from_quat(&q);
            }
        } else {
            mathutil_mtxA_from_mtx(bone->mtx);
        }
        mot_mtxA_set_translate(&pos);
        mathutil_mtxA_scale_xyz(bone->scale.x, bone->scale.y, bone->scale.z);
        mathutil_mtxA_to_mtx(bone->mtx);
    }
}

/* Converts degrees to a 16-bit angle (0x10000 = full turn). */
static inline s16 mot_deg_to_s16(f32 deg) { return (s16)(s32)(182.04445f * deg); }

/* Poses one bone at the current frame of the motion (`prev`: the old motion that is being faded out, from its
 * channels MOT_CH_PREV on): its position, rotation and scale (the comments below); under MOT_MODEL_MIRROR
 * the keys of its mirror bone (not with MOT_MIRROR_OWN_KEYS), the flagged axes negated and an extra rotation.
 * An IK chain end calls mot_bone_solve_ik (0x44A74). A bone with a parent, except an IK chain end, is left with
 * bone->pos in the parent bone's space. */
/* @orig main_rel 0x000438AC */
static void mot_bone_pose(MotModel* mot, MotBone* bone, BOOL prev) {
    MotBone* src = bone;
    MotBone* parent;
    MtxPtr a = mathutil_scratch()->mtxa;
    Vec parent_scale;
    Vec pos;
    Vec rot;
    f32 frame;
    u16 ch;

    if (prev) {
        frame = mot->play_prev.frame;
        ch = MOT_CH_PREV;
    } else {
        ch = 0;
        frame = mot->play.frame;
    }
    /* Matrix A: identity without a parent; with a parent and MOT_BONE_NO_ROT its 3 x 3 part set to identity
     * (its translation kept); else the parent bone's matrix. parent_scale: 1 in the first two cases, else the
     * parent's scale. */
    if (bone->parent == 0xFFFF) {
        mathutil_mtxA_from_identity();
        parent_scale.x = 1.0f;
        parent_scale.y = 1.0f;
        parent_scale.z = 1.0f;
    } else if (bone->flags & MOT_BONE_NO_ROT) {
        mathutil_mtxA_sq_from_identity();
        parent_scale.x = 1.0f;
        parent_scale.y = 1.0f;
        parent_scale.z = 1.0f;
    } else {
        parent = &mot->bones[bone->parent];
        mathutil_mtxA_from_mtx(parent->mtx);
        parent_scale = parent->scale;
    }
    if ((mot->state & MOT_MODEL_MIRROR) && !(bone->mirror->flags & MOT_MIRROR_OWN_KEYS)) {
        src = &mot->bones[bone->mirror->bone];
    }

    /* The position: an IK chain end places its offset by matrix A first, then takes its keyed components from
     * the translation keys; the other bones take the keys first and are placed by A after. Under
     * MOT_MODEL_MIRROR the flagged axes are negated right after the keys. */
    if (bone->flags & MOT_BONE_IK) {
        mathutil_mtxA_tf_point(&bone->offset, &pos);
        mot_bone_eval_keys(&pos, src, ch + MOT_CH_POS, frame);
        if (mot->state & MOT_MODEL_MIRROR) {
            if (bone->mirror->flags & MOT_MIRROR_NEG_POS_X) {
                pos.x = -pos.x;
            }
            if (bone->mirror->flags & MOT_MIRROR_NEG_POS_Y) {
                pos.y = -pos.y;
            }
            if (bone->mirror->flags & MOT_MIRROR_NEG_POS_Z) {
                pos.z = -pos.z;
            }
        }
    } else {
        pos = bone->offset;
        mot_bone_eval_keys(&pos, src, ch + MOT_CH_POS, frame);
        if (mot->state & MOT_MODEL_MIRROR) {
            if (bone->mirror->flags & MOT_MIRROR_NEG_POS_X) {
                pos.x = -pos.x;
            }
            if (bone->mirror->flags & MOT_MIRROR_NEG_POS_Y) {
                pos.y = -pos.y;
            }
            if (bone->mirror->flags & MOT_MIRROR_NEG_POS_Z) {
                pos.z = -pos.z;
            }
        }
        mathutil_mtxA_tf_point(&pos, &pos);
    }
    /* Matrix A takes the position as its translation (kept in bone->pos), then the rest rotation and, under
     * MOT_MODEL_MIRROR, the mirror's turns rot_z, rot_y, rot_x times 45 degrees. */
    mot_mtxA_set_translate(&pos);
    bone->pos.x = a[0][3];
    bone->pos.y = a[1][3];
    bone->pos.z = a[2][3];
    rot.x = 0.0f;
    rot.y = 0.0f;
    rot.z = 0.0f;
    mathutil_mtxA_mult_right(bone->rest_mtx);
    if (mot->state & MOT_MODEL_MIRROR) {
        mathutil_mtxA_rotate_z(mot_deg_to_s16((f32)(bone->mirror->rot_z * 45)));
        mathutil_mtxA_rotate_y(mot_deg_to_s16((f32)(bone->mirror->rot_y * 45)));
        mathutil_mtxA_rotate_x(mot_deg_to_s16((f32)(bone->mirror->rot_x * 45)));
    }
    if (bone->flags & MOT_BONE_IK) {
        mathutil_mtxA_to_mtx(bone->mtx);
        mot_bone_solve_ik(mot, bone);
    }
    /* The rotation keys (degrees; under MOT_MODEL_MIRROR the flagged axes negated); without keys and without
     * MOT_BONE_NO_ROT the second rest rotation. */
    if (mot_bone_eval_keys(&rot, src, ch + MOT_CH_ROT, frame)) {
        if (mot->state & MOT_MODEL_MIRROR) {
            if (bone->mirror->flags & MOT_MIRROR_NEG_ROT_X) {
                rot.x = -rot.x;
            }
            if (bone->mirror->flags & MOT_MIRROR_NEG_ROT_Y) {
                rot.y = -rot.y;
            }
            if (bone->mirror->flags & MOT_MIRROR_NEG_ROT_Z) {
                rot.z = -rot.z;
            }
        }
        mathutil_mtxA_rotate_z(mot_deg_to_s16(rot.z));
        mathutil_mtxA_rotate_y(mot_deg_to_s16(rot.y));
        mathutil_mtxA_rotate_x(mot_deg_to_s16(rot.x));
    } else if (!(bone->flags & MOT_BONE_NO_ROT)) {
        mathutil_mtxA_mult_right(bone->rest_rot_mtx);
    }
    /* The scale: 1, keyed components from the scale keys, times parent_scale. Then bone->mtx = matrix A and, for
     * a bone that has a parent and is not an IK chain end, bone->pos back through the rigid inverse of the parent
     * bone's matrix. */
    bone->scale.x = 1.0f;
    bone->scale.y = 1.0f;
    bone->scale.z = 1.0f;
    mot_bone_eval_keys(&bone->scale, src, ch + MOT_CH_SCALE, frame);
    bone->scale.x = bone->scale.x * parent_scale.x;
    bone->scale.y = bone->scale.y * parent_scale.y;
    bone->scale.z = bone->scale.z * parent_scale.z;
    mathutil_mtxA_to_mtx(bone->mtx);
    if (!(bone->flags & MOT_BONE_IK) && bone->parent != 0xFFFF) {
        mathutil_mtxA_from_mtx(mot->bones[bone->parent].mtx);
        mathutil_mtxA_rigid_inv_tf_point(&bone->pos, &bone->pos);
    }
}

/* Poses one bone between frames `frame_a` and `frame_b` of the motion (t = 0..1; the channels interpolated
 * linearly between the two frames' values): as 0x438AC but without the mirror's keys (MOT_MODEL_MIRROR only
 * negates the rotation about x and y) and an IK chain end bends its chain after the scale. */
/* @orig main_rel 0x00043E08 */
static void mot_bone_pose_between(MotModel* mot, MotBone* bone, u16 frame_a, u16 frame_b, f32 t) {
    MotBone* parent;
    MtxPtr m = mathutil_scratch()->mtxa;
    Vec parent_scale;
    Vec a;
    Vec b;
    Vec scale_a;
    Vec rot_b;

    if (bone->parent == 0xFFFF) {
        mathutil_mtxA_from_identity();
        parent_scale.x = 1.0f;
        parent_scale.y = 1.0f;
        parent_scale.z = 1.0f;
    } else if (bone->flags & MOT_BONE_NO_ROT) {
        mathutil_mtxA_sq_from_identity();
        parent_scale.x = 1.0f;
        parent_scale.y = 1.0f;
        parent_scale.z = 1.0f;
    } else {
        parent = &mot->bones[bone->parent];
        mathutil_mtxA_from_mtx(parent->mtx);
        parent_scale = parent->scale;
    }

    if (bone->flags & MOT_BONE_IK) {
        mathutil_mtxA_tf_point(&bone->offset, &b);
        a = b;
        mot_bone_eval_keys(&a, bone, MOT_CH_POS, (f32)frame_a);
        mot_bone_eval_keys(&b, bone, MOT_CH_POS, (f32)frame_b);
        mathutil_vec_lerp(t, &a, &b, &b);
    } else {
        b = bone->offset;
        a = bone->offset;
        mot_bone_eval_keys(&a, bone, MOT_CH_POS, (f32)frame_a);
        mot_bone_eval_keys(&b, bone, MOT_CH_POS, (f32)frame_b);
        mathutil_vec_lerp(t, &a, &b, &b);
        mathutil_mtxA_tf_point(&b, &b);
    }
    mot_mtxA_set_translate(&b);
    bone->pos.x = m[0][3];
    bone->pos.y = m[1][3];
    bone->pos.z = m[2][3];
    mathutil_mtxA_mult_right(bone->rest_mtx);

    /* port: the original leaves rot_b uninitialised (the channels without keys keep stack garbage) and reuses
     * `a` (still the position) for the rotation at frame_a; natively rot_b starts at 0 */
    rot_b.x = 0.0f;
    rot_b.y = 0.0f;
    rot_b.z = 0.0f;
    if (mot_bone_eval_keys(&rot_b, bone, MOT_CH_ROT, (f32)frame_b)) {
        mot_bone_eval_keys(&a, bone, MOT_CH_ROT, (f32)frame_a);
        mathutil_vec_lerp(t, &a, &rot_b, &rot_b);
        if (mot->state & MOT_MODEL_MIRROR) {
            rot_b.x = -rot_b.x;
            rot_b.y = -rot_b.y;
        }
        mathutil_mtxA_rotate_z(mot_deg_to_s16(rot_b.z));
        mathutil_mtxA_rotate_y(mot_deg_to_s16(rot_b.y));
        mathutil_mtxA_rotate_x(mot_deg_to_s16(rot_b.x));
    } else {
        mathutil_mtxA_mult_right(bone->rest_rot_mtx);
    }

    scale_a.x = 1.0f;
    scale_a.y = 1.0f;
    scale_a.z = 1.0f;
    bone->scale.x = 1.0f;
    bone->scale.y = 1.0f;
    bone->scale.z = 1.0f;
    mot_bone_eval_keys(&scale_a, bone, MOT_CH_SCALE, (f32)frame_a);
    mot_bone_eval_keys(&bone->scale, bone, MOT_CH_SCALE, (f32)frame_b);
    mathutil_vec_lerp(t, &scale_a, &bone->scale, &bone->scale);
    bone->scale.x = bone->scale.x * parent_scale.x;
    bone->scale.y = bone->scale.y * parent_scale.y;
    bone->scale.z = bone->scale.z * parent_scale.z;
    if (bone->flags & MOT_BONE_IK) {
        mot_bone_solve_ik(mot, bone);
    } else {
        mathutil_mtxA_to_mtx(bone->mtx);
        if (bone->parent != 0xFFFF) {
            mathutil_mtxA_from_mtx(mot->bones[bone->parent].mtx);
            mathutil_mtxA_rigid_inv_tf_point(&bone->pos, &bone->pos);
        }
    }
}

/* The value of a key channel (`key_num` keys) at `frame`: the first / last key's value outside the keys,
 * otherwise interpolated to the next key (MOT_KEY_HERMITE: with the two slopes, per frame / 30; MOT_KEY_LINEAR;
 * else constant). Written out three times in 0x442D8. */
static inline f32 mot_keys_eval(const MotKey* keys, u16 key_num, f32 frame) {
    const MotKey* key;
    f32 start;
    f32 len;
    f32 v0;
    f32 v1;
    f32 tan_out;
    f32 tan_in;
    f32 t;
    f32 t2;
    f32 t3;
    s32 i;

    if (frame < (f32)keys[0].frame) {
        return keys[0].value;
    }
    if (frame >= (f32)keys[key_num - 1].frame) {
        return keys[key_num - 1].value;
    }
    for (i = 0; frame >= (f32)keys[i + 1].frame; i++) {
    }
    key = &keys[i];
    start = (f32)key[0].frame;
    len = (f32)(key[1].frame - key[0].frame);
    v0 = key[0].value;
    v1 = key[1].value;
    tan_out = key[0].tan_out;
    tan_in = key[1].tan_in;
    t = (frame - start) / len;
    switch (key[0].flags & 3) {
    case MOT_KEY_LINEAR:
        return v0 + t * (v1 - v0);
    case MOT_KEY_HERMITE:
        t2 = t * t;
        t3 = t2 * t;
        return (v0 * (1.0f + (2.0f * t3 - 3.0f * t2)) + v1 * (-2.0f * t3 + 3.0f * t2)) +
               (0.033333335f * len) * (tan_out * (t + (t3 - 2.0f * t2)) + tan_in * (t3 - t2));
    default:
        return v0;
    }
}

/* Evaluates the three key channels ch, ch + 1, ch + 2 of a bone at `frame` into out->x, y, z; channels
 * without keys leave their component as it is. TRUE when at least one channel has keys. */
/* @orig main_rel 0x000442D8 */
static BOOL mot_bone_eval_keys(Vec* out, const MotBone* bone, u16 ch, f32 frame) {
    BOOL found = FALSE;
    u16 c;

    c = ch;
    if (bone->key_num[c] != 0) {
        out->x = mot_keys_eval(bone->keys[c], bone->key_num[c], frame);
        found = TRUE;
    }
    c = (u16)(ch + 1);
    if (bone->key_num[c] != 0) {
        out->y = mot_keys_eval(bone->keys[c], bone->key_num[c], frame);
        found = TRUE;
    }
    c = (u16)(ch + 2);
    if (bone->key_num[c] != 0) {
        out->z = mot_keys_eval(bone->keys[c], bone->key_num[c], frame);
        found = TRUE;
    }
    return found;
}

/* The body of mot_mtxA_aim_x (the original inlines it into mot_bone_solve_ik). The cross products as the
 * original computes them: the first product rounded, the second one fused (fnmsubs). */
static inline void mot_mtxA_aim_x_inline(const Vec* dir) {
    MtxPtr m = g_mtxa;
    Vec y;
    Vec z;

    z.x = m[0][2];
    z.y = m[1][2];
    z.z = m[2][2];
    y.x = ppc_fnmsubs(z.z, dir->y, z.y * dir->z);
    y.y = ppc_fnmsubs(z.x, dir->z, z.z * dir->x);
    y.z = ppc_fnmsubs(z.y, dir->x, z.x * dir->y);
    mathutil_vec_normalize_len(&y);
    z.x = ppc_fnmsubs(dir->z, y.y, dir->y * y.z);
    z.y = ppc_fnmsubs(dir->x, y.z, dir->z * y.x);
    z.z = ppc_fnmsubs(dir->y, y.x, dir->x * y.y);
    m[0][0] = dir->x;
    m[1][0] = dir->y;
    m[2][0] = dir->z;
    m[0][1] = y.x;
    m[1][1] = y.y;
    m[2][1] = y.z;
    m[0][2] = z.x;
    m[1][2] = z.y;
    m[2][2] = z.z;
}

/* Turns matrix A so that its X axis is `dir` (normalised): Y becomes the normalised cross product of the old Z
 * axis and dir, Z the cross product of dir and the new Y; the translation stays. */
/* @orig main_rel 0x00044884 */
void mot_mtxA_aim_x(const Vec* dir) { mot_mtxA_aim_x_inline(dir); }

/* Rotates matrix A (about its translation) by the shortest rotation that turns its X axis into `dir`. */
/* @orig main_rel 0x000449A8 */
void mot_mtxA_turn_x_to(const Vec* dir) {
    MtxPtr m = g_mtxa;
    Mtx saved;
    Quaternion q;
    Vec x_axis;
    Vec tl;

    x_axis.x = m[0][0];
    x_axis.y = m[1][0];
    x_axis.z = m[2][0];
    mathutil_mtxA_to_mtx(saved);
    tl.x = mathutil_scratch()->mtxa[0][3];
    tl.y = mathutil_scratch()->mtxa[1][3];
    tl.z = mathutil_scratch()->mtxa[2][3];
    mathutil_quat_from_dirs(&q, &x_axis, dir);
    mathutil_mtxA_from_quat(&q);
    mathutil_mtxA_mult_right(saved);
    mot_mtxA_set_translate(&tl);
}

/* Bends the IK chain that ends at `bone` (MOT_BONE_IK; not with MOT_BONE_IK_OFF) so that the bone reaches the
 * position its pose gave it: the chain is up to two bones above it, closed by the bone flagged
 * MOT_BONE_IK_ROOT. With two links (e.g. upper arm and forearm) the joint between them is placed by the law of
 * cosines on the side MOT_BONE_IK_BEND picks, the first link points at the joint and the second at the bone;
 * with one link it points at the bone. Then the bone sits at its length along the last link. Matrix A is
 * left at the bone's new matrix. */
/* @orig main_rel 0x00044A74 */
static void mot_bone_solve_ik(MotModel* mot, MotBone* bone) {
    MotBone* bones = mot->bones;
    MotBone* chain[3];
    MotBone* b;
    MotBone* root;
    MtxPtr m;
    Vec d;
    Vec e;
    Vec joint;
    f32 dist;
    f32 x;
    f32 h;
    f32 c;
    f32 len;
    s32 n = 0;

    if (bone->flags & MOT_BONE_IK_OFF) {
        return;
    }
    b = &bones[bone->parent];
    while (!(b->flags & MOT_BONE_IK_ROOT)) {
        if (n == 2) {
            break;
        }
        /* port: the original also stops when b->parent == -1, a test a u16 never passes (left out) */
        chain[n] = b;
        n++;
        b = &bones[b->parent];
    }
    if (n == 0 || (n == 1 && chain[0]->length > 1.1920929e-07f)) {
        chain[n] = b;
        n++;
    }

    /* from the start of the chain towards the bone */
    mathutil_mtxA_from_mtx(b->mtx);
    m = g_mtxa;
    d.x = bone->mtx[0][3] - m[0][3];
    d.y = bone->mtx[1][3] - m[1][3];
    d.z = bone->mtx[2][3] - m[2][3];
    dist = mathutil_sqrt(ppc_len2(d.x, d.y, d.z));
    mathutil_vec_normalize_len(&d);
    mot_mtxA_aim_x_inline(&d);
    if (n > 1) {
        /* the joint: x along the line to the bone, h away from it */
        c = chain[0]->length;
        x = ((c * c - bone->length * bone->length) + dist * dist) / (2.0f * dist);
        if (c > x) {
            h = mathutil_sqrt(c * c - x * x);
        } else {
            x = c;
            h = 0.0f;
        }
        if (!(chain[0]->flags & MOT_BONE_IK_BEND)) {
            h = -h;
        }
        mathutil_mtxA_tf_vec_xyz(&e, x, h, 0.0f);
        root = chain[1];
        joint.x = root->mtx[0][3] + e.x;
        joint.y = root->mtx[1][3] + e.y;
        joint.z = root->mtx[2][3] + e.z;
        mathutil_vec_normalize_len(&e);
        mot_mtxA_aim_x_inline(&e);
        mathutil_mtxA_to_mtx(root->mtx);
        /* the second link: from the joint to the bone */
        e.x = bone->mtx[0][3] - joint.x;
        e.y = bone->mtx[1][3] - joint.y;
        e.z = bone->mtx[2][3] - joint.z;
        mathutil_vec_normalize_len(&e);
        mot_mtxA_aim_x_inline(&e);
        mot_mtxA_set_translate(&joint);
        mathutil_mtxA_to_mtx(chain[0]->mtx);
    } else {
        mathutil_mtxA_to_mtx(chain[0]->mtx);
    }

    m = mathutil_scratch()->mtxa;
    len = bone->length;
    m[0][3] = ppc_fmadds(m[0][0], len, m[0][3]);
    m[1][3] = ppc_fmadds(m[1][0], len, m[1][3]);
    m[2][3] = ppc_fmadds(m[2][0], len, m[2][3]);
    if (bone->flags & MOT_BONE_NO_ROT) {
        mathutil_mtxA_sq_from_identity();
    }
    mathutil_mtxA_to_mtx(bone->mtx);
}

/* ------------------------------------------------------------------------------------------------
 * port: native ".mta" motion lists
 * --------------------------------------------------------------------------------------------- */

/* port: builds the native motion list of the ".mta" file `file` of `size` bytes (main/mta_file.h) in one block of
 * the current game heap, where the console keeps the file itself; the file is not needed afterwards. A malformed
 * file stops the program (the files come from the game disc). No console counterpart: the loaders (rob.c
 * main_rel 0x9617C, background.c main_rel 0x9D420) call it where the console uses the file in place. */
MotNameList* mot_mta_load(const void* file, u32 size) {
    u32 native_size = mta_file_measure(file, size, NULL);
    MotNameList* list;
    void* block;

    GAME_ASSERT_LINE(native_size != 0, 1590, "mot_mta_load: malformed .mta motion file");
    block = alloc_malloc(g_main_heap, native_size, "motasglist.c", 0);
    GAME_ASSERT_LINE(block != NULL, 1592, "mot_mta_load: out of memory");
    list = mta_file_build(block, native_size, file, size);
    list->heap = g_main_heap;
    return list;
}

/* port: frees a motion list of mot_mta_load (from the heap it was allocated from). */
void mot_mta_free(const MotNameList* list) {
    alloc_free(list->heap, (void*)list, "motasglist.c", 0);
}
