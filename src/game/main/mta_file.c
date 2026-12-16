/* mta_file.c - the ".mta" motion file converter (port; the file format and the native form are described in
 * mta_file.h). The file is checked and measured in one pass and converted in a second one into a single block:
 * the MotNameList, its motions, their bones, channels and keys, then the names. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/mta_file.h"
/* clang-format on */

#include <stdint.h>

/* ------------------------------------------------------------------------------------------------
 * File layout (big-endian; read with read_be_*)
 * --------------------------------------------------------------------------------------------- */

typedef struct MtaFileHeader {
    /* 0x0 */ u8 count[4];
    /* 0x4 */ u8 names[4];     /* offset of the names */
    /* 0x8 */ u8 motions[][4]; /* [count]: offset of each motion */
} MtaFileHeader;

typedef struct MtaFileMotion {
    /* 0x0 */ u8 frame_num[2];
    /* 0x2 */ u8 bone_num[2];
    /* 0x4 */ /* the bones */
} MtaFileMotion;

typedef struct MtaFileBone {
    /* 0x0 */ u8 mask[2];
    /* 0x2 */ u8 unused_2[2]; /* not used by the game; mta_file.c copies it */
    /* 0x4 */ /* one MtaFileChannel per bit set in mask (bits 0..8) */
} MtaFileBone;

typedef struct MtaFileChannel {
    /* 0x0 */ u8 key_num[2];
    /* 0x2 */ u8 unused_2[2]; /* not used by the game; mta_file.c copies it */
    /* 0x4 */ /* MtaFileKey keys[key_num] */
} MtaFileChannel;

typedef struct MtaFileKey {
    /* 0x0 */ u8 flags[2];
    /* 0x2 */ u8 frame[2];
    /* 0x4 */ u8 value[4];   /* f32 */
    /* 0x8 */ u8 tan_in[4];  /* f32 */
    /* 0xC */ u8 tan_out[4]; /* f32 */
} MtaFileKey;                /* size = 0x10 */

/* ------------------------------------------------------------------------------------------------
 * Converter
 * --------------------------------------------------------------------------------------------- */

/* Bigger native lists are taken as malformed files (the largest file of the game needs less than 1 MB). */
#define MTA_NATIVE_SIZE_MAX 0x10000000u

/* Totals of a file (64-bit: the bound below is checked after each motion, and one motion adds at most 0xFFFF bones,
 * 9 channels per bone and the keys of the file per channel). */
typedef struct MtaTotals {
    u64 bones;
    u64 chans;
    u64 keys;
    u32 clipped_motions;
} MtaTotals;

/* Where each part of the native list starts in the block (bytes). */
typedef struct MtaLayout {
    u64 motions;
    u64 bones;
    u64 chans;
    u64 keys;
    u64 names;
    u64 size;
} MtaLayout;

/* The next free element of each array of the block while building (unused while measuring). */
typedef struct MtaBuild {
    MotMotionBone* bones;
    MotChannel* chans;
    MotKey* keys;
} MtaBuild;

/* `n` rounded up to a multiple of 8. Caller: mta_file_scan. */
static u64 mta_align8(u64 n) { return (n + 7u) & ~(u64)7u; }

/* Bytes the bones, channels and keys counted in `totals` take natively. */
static u64 mta_totals_size(const MtaTotals* totals) {
    return totals->bones * sizeof(MotMotionBone) + totals->chans * sizeof(MotChannel) + totals->keys * sizeof(MotKey);
}

/* Checks the header and the names of a file: the motion count, the names offset and the bytes of the `count`
 * names. FALSE when one of them is outside the file. */
static BOOL mta_file_read_header(const u8* file, u32 size, u32* count, u32* names, u32* names_size) {
    const MtaFileHeader* hdr = (const MtaFileHeader*)file;
    u32 p;
    u32 i;
    const u8* end;

    if (file == NULL || size < sizeof(MtaFileHeader)) {
        return FALSE;
    }
    *count = read_be_u32(hdr->count);
    *names = read_be_u32(hdr->names);
    /* bit 31 is the relocated flag of the console: a file never has it */
    if ((*count & MOT_NAME_LIST_RELOCATED) || *count > (size - sizeof(MtaFileHeader)) / 4 || *names > size) {
        return FALSE;
    }
    p = *names;
    for (i = 0; i < *count; i++) {
        end = memchr(file + p, '\0', size - p);
        if (end == NULL) {
            return FALSE;
        }
        p = (u32)(end - file) + 1;
    }
    *names_size = p - *names;
    return TRUE;
}

/* Walks the motion at `offset` the way main_rel 0x4270C does (bone after bone, channel after channel, with no
 * regard to where the next motion starts) and adds it to `totals`. With `build`, also fills `motion` and the
 * bones, channels and keys from the arrays of `build`. Channels the console reads past the end of the file and
 * everything after them get no keys (cleared from the bone's mask). FALSE when the motion header itself is
 * outside the file. */
static BOOL mta_file_walk_motion(const u8* file, u32 size, u32 offset, MotMotion* motion, MtaBuild* build,
                                 MtaTotals* totals) {
    const MtaFileMotion* fmotion;
    const MtaFileBone* fbone;
    const MtaFileChannel* fchan;
    const MtaFileKey* fkey;
    MotMotionBone* bone = NULL;
    MotChannel* chan;
    MotKey* key;
    u32 bone_num;
    u32 key_num = 0;
    u32 p;
    u32 b;
    u32 ch;
    u32 k;
    u16 mask;
    BOOL clipped = FALSE;

    if (offset > size || size - offset < sizeof(MtaFileMotion)) {
        return FALSE;
    }
    /* The motion header: frame and bone counts (big-endian). */
    fmotion = (const MtaFileMotion*)(file + offset);
    bone_num = read_be_u16(fmotion->bone_num);
    if (build != NULL) {
        motion->frame_num = read_be_u16(fmotion->frame_num);
        motion->bone_num = (u16)bone_num;
        motion->bones = bone_num != 0 ? build->bones : NULL;
    }
    totals->bones += bone_num;
    p = offset + sizeof(MtaFileMotion);
    /* Bone after bone: its channel mask, then for each bit set (MOT_MTA_CH_NUM channels, in order) a channel header
     * and key_num keys of 0x10 bytes. From the first part that does not fit in the file on, `clipped` is set and
     * the remaining channels are left out of the masks. */
    for (b = 0; b < bone_num; b++) {
        if (build != NULL) {
            bone = build->bones++;
            bone->mask = 0;
            bone->unused_2 = 0;
            bone->chans = NULL;
        }
        if (clipped || size - p < sizeof(MtaFileBone)) {
            clipped = TRUE;
            continue;
        }
        fbone = (const MtaFileBone*)(file + p);
        mask = read_be_u16(fbone->mask);
        if (build != NULL) {
            bone->mask = mask;
            bone->unused_2 = read_be_u16(fbone->unused_2);
        }
        p += sizeof(MtaFileBone);
        for (ch = 0; ch < MOT_MTA_CH_NUM; ch++) {
            if (!(mask & (1u << ch))) {
                continue;
            }
            if (!clipped) {
                if (size - p < sizeof(MtaFileChannel)) {
                    clipped = TRUE;
                } else {
                    key_num = read_be_u16(((const MtaFileChannel*)(file + p))->key_num);
                    if ((size - p - sizeof(MtaFileChannel)) / sizeof(MtaFileKey) < key_num) {
                        clipped = TRUE;
                    }
                }
            }
            if (clipped) {
                if (build != NULL) {
                    bone->mask &= (u16) ~(1u << ch);
                }
                continue;
            }
            totals->chans++;
            totals->keys += key_num;
            if (build != NULL) {
                fchan = (const MtaFileChannel*)(file + p);
                chan = build->chans++;
                if (bone->chans == NULL) {
                    bone->chans = chan;
                }
                chan->key_num = (u16)key_num;
                chan->unused_2 = read_be_u16(fchan->unused_2);
                chan->keys = build->keys;
                fkey = (const MtaFileKey*)(file + p + sizeof(MtaFileChannel));
                for (k = 0; k < key_num; k++, fkey++) {
                    key = build->keys++;
                    key->flags = read_be_u16(fkey->flags);
                    key->frame = read_be_u16(fkey->frame);
                    key->value = read_be_f32(fkey->value);
                    key->tan_in = read_be_f32(fkey->tan_in);
                    key->tan_out = read_be_f32(fkey->tan_out);
                }
            }
            p += sizeof(MtaFileChannel) + key_num * sizeof(MtaFileKey);
        }
    }
    /* A motion with parts left out is counted in totals->clipped_motions. */
    if (clipped) {
        totals->clipped_motions++;
    }
    return TRUE;
}

/* Checks and measures a file: its header values, totals and the layout of its native list. A malformed file
 * whose native list would exceed MTA_NATIVE_SIZE_MAX is given up as soon as the motions walked so far exceed it
 * (otherwise a small file with many motions announcing 0xFFFF bones would take billions of steps). */
static BOOL mta_file_scan(const u8* file, u32 size, u32* count, u32* names, u32* names_size, MtaTotals* totals,
                          MtaLayout* layout) {
    const MtaFileHeader* hdr = (const MtaFileHeader*)file;
    u32 i;

    if (!mta_file_read_header(file, size, count, names, names_size)) {
        return FALSE;
    }
    memset(totals, 0, sizeof(*totals));
    for (i = 0; i < *count; i++) {
        if (!mta_file_walk_motion(file, size, read_be_u32(hdr->motions[i]), NULL, NULL, totals) ||
            mta_totals_size(totals) > MTA_NATIVE_SIZE_MAX) {
            return FALSE;
        }
    }
    layout->motions = mta_align8(sizeof(MotNameList));
    layout->bones = layout->motions + mta_align8((u64)*count * sizeof(MotMotion));
    layout->chans = layout->bones + mta_align8(totals->bones * sizeof(MotMotionBone));
    layout->keys = layout->chans + mta_align8(totals->chans * sizeof(MotChannel));
    layout->names = layout->keys + mta_align8(totals->keys * sizeof(MotKey));
    layout->size = layout->names + mta_align8(*names_size);
    return layout->size <= MTA_NATIVE_SIZE_MAX;
}

/* The console used the .mta file in place; here its native list is built instead, and this measures it (with
 * mta_file_scan). */
u32 mta_file_measure(const void* file, u32 size, MtaFileInfo* info) {
    MtaTotals totals;
    MtaLayout layout;
    u32 count;
    u32 names;
    u32 names_size;

    if (info != NULL) {
        memset(info, 0, sizeof(*info));
    }
    if (!mta_file_scan(file, size, &count, &names, &names_size, &totals, &layout)) {
        return 0;
    }
    if (info != NULL) {
        info->native_size = (u32)layout.size;
        info->motion_num = count;
        info->bone_num = (u32)totals.bones;
        info->chan_num = (u32)totals.chans;
        info->key_num = (u32)totals.keys;
        info->names_size = names_size;
        info->clipped_motions = totals.clipped_motions;
    }
    return (u32)layout.size;
}

/* The native list replaces the console's use of the file in place: the list header at the start of `dst`, the
 * motions, bones, channels, keys and names at the offsets mta_file_scan laid out; each motion is filled by
 * mta_file_walk_motion and the names are copied. */
MotNameList* mta_file_build(void* dst, u32 dst_size, const void* file, u32 size) {
    const u8* src = file;
    const MtaFileHeader* hdr = file;
    u8* block = dst;
    MtaTotals totals;
    MtaTotals check;
    MtaLayout layout;
    MtaBuild build;
    MotNameList* list;
    MotMotion* motions;
    char* names;
    u32 count;
    u32 names_off;
    u32 names_size;
    u32 i;

    if (block == NULL || ((uintptr_t)block & 7u) != 0 ||
        !mta_file_scan(src, size, &count, &names_off, &names_size, &totals, &layout) || dst_size < layout.size) {
        return NULL;
    }
    list = (MotNameList*)block;
    motions = (MotMotion*)(block + layout.motions);
    build.bones = (MotMotionBone*)(block + layout.bones);
    build.chans = (MotChannel*)(block + layout.chans);
    build.keys = (MotKey*)(block + layout.keys);
    names = (char*)(block + layout.names);

    memset(&check, 0, sizeof(check));
    for (i = 0; i < count; i++) {
        mta_file_walk_motion(src, size, read_be_u32(hdr->motions[i]), &motions[i], &build, &check);
    }
    memcpy(names, src + names_off, names_size);

    list->count = count;
    list->names = names;
    list->motions = count != 0 ? motions : NULL;
    list->heap = -1;
    return list;
}
