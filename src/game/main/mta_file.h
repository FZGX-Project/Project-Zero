/* mta_file.h - ".mta" motion files (port): their native form (MotNameList and the motions it leads to) and the
 * converter that builds it from the big-endian file.
 *
 * The file (big-endian, offsets from the start of the file):
 *   0x00 u32 count             number of motions
 *   0x04 u32 names             offset of the motion names: `count` 0-terminated strings one after the other
 *   0x08 u32 motions[count]    offset of each motion
 *   a motion: u16 frame_num, u16 bone_num, then bone after bone a u16 mask (bit n: channel n has keys; the
 *     MOT_MTA_CH_NUM channels are scale x, y, z, rotation x, y, z, translation x, y, z), a u16 (0) and, for each
 *     bit set in channel order, a channel: u16 key_num, u16 (0), then key_num keys of 0x10 bytes (MotKey).
 *   The names come last; the file is padded to a multiple of 32 bytes (all but motion/tanaka.mta).
 *
 * On the console the game uses the file in place: game 0x41328 (mot_name_list_relocate) turns the names offset and
 * the motion offsets into pointers, and main_rel 0x4270C (mot_model_set_motion) walks a motion's bones and channels
 * with a running pointer, pointing the bones at the keys in the file. Natively the loaders (rob.c main_rel 0x9617C,
 * background.c main_rel 0x9D420) build the native MotNameList with real pointers (mot_mta_load, motasglist.c,
 * which uses mta_file_measure / mta_file_build) and release the file; nothing points into the file afterwards.
 *
 * A quirk of the files is kept: some motions announce more bones than they hold (goroh_face.mta motions 0, 1 and 7
 * have data for 35 of 49 bones; arrow_owl.mta motion 1, SAND_BIRD_test.mta motion 2 and a few others only empty
 * bone headers, fewer than the bone count). The console reads a motion's bones one after the other without
 * regard to where the next motion starts, so it takes the bytes that follow (the next motion, the names) as the
 * remaining bones. The converter reads them the same way, so everything the console reads inside the file is the
 * same natively; where the console would read past the end of the file (whatever memory follows it), the
 * remaining channels and bones of that motion get no keys (MtaFileInfo.clipped_motions counts these motions). */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_MTA_FILE_H
#define FZGX_MAIN_MTA_FILE_H

#include "game.h"

/* Channels of a bone in a motion, in file order: scale x, y, z, rotation x, y, z, translation x, y, z
 * (bit n of MotMotionBone.mask). */
#define MOT_MTA_CH_NUM 9

/* A key of a motion channel (MotBone.keys points at them): the file's key in native byte order. */
typedef struct MotKey {
    /* 0x0 */ u16 flags; /* bits 0-1: interpolation to the next key (MOT_KEY_*) */
    /* 0x2 */ u16 frame;
    /* 0x4 */ f32 value;
    /* 0x8 */ f32 tan_in;  /* slope at this key (from the previous key) */
    /* 0xC */ f32 tan_out; /* slope at this key (to the next key) */
} MotKey;                  /* size = 0x10 */
#define MOT_KEY_HERMITE 0
#define MOT_KEY_LINEAR 1 /* 2, 3: constant */

/* An animated channel of a motion bone. */
typedef struct MotChannel {
    /* 0x0 */ u16 key_num;
    /* 0x2 */ u16 unused_2; /* not used by the game; mta_file.c copies it */
    /* 0x4 */ const MotKey* keys; /* port: key_num keys; on the console they follow the channel header */
} MotChannel;

/* A bone of a motion. */
typedef struct MotMotionBone {
    /* 0x0 */ u16 mask; /* bit n (n < MOT_MTA_CH_NUM): channel n is animated */
    /* 0x2 */ u16 unused_2; /* not used by the game; mta_file.c copies it */
    /* 0x4 */ const MotChannel* chans; /* port: one channel per bit set in mask (bits 0..8), in channel order; on
                                          the console the channels follow the bone header */
} MotMotionBone;

/* A motion. */
typedef struct MotMotion {
    /* 0x0 */ u16 frame_num;
    /* 0x2 */ u16 bone_num;               /* bones announced (main_rel 0x4270C poses at most the model's count) */
    /* 0x4 */ const MotMotionBone* bones; /* port: bone_num bones; on the console they follow the motion header */
} MotMotion;

/* A list of names, e.g. the motions of a pilot model (SelCarAnim.names; SelCarMotion.motions points at one as
 * well): game 0x41418 returns the n-th name, game 0x41488 finds a name. The native form of a ".mta" file
 * (see above). */
typedef struct MotNameList {
    /* 0x00 */ u32 count;                /* the number of names in bits 0..30 (the interview module reads the low 16);
                                            MOT_NAME_LIST_RELOCATED */
    /* 0x04 */ const char* names;        /* the names one after the other, each 0-terminated */
    /* 0x08 */ const MotMotion* motions; /* port: one motion per name; in the console file `count` offsets that game
                                            0x41328 turns into pointers */
    s32 heap;                            /* port: the game heap holding the list (mot_mta_load; -1: none) */
} MotNameList;
/* MotNameList.count: the list was relocated (game 0x41328). */
#define MOT_NAME_LIST_RELOCATED 0x80000000u

/* What mta_file_measure found in a file. */
typedef struct MtaFileInfo {
    u32 native_size; /* bytes of the native list (mta_file_build) */
    u32 motion_num;
    u32 bone_num;        /* bones of all motions (as announced) */
    u32 chan_num;        /* animated channels of all motions */
    u32 key_num;         /* keys of all motions */
    u32 names_size;      /* bytes of the names (with their terminators) */
    u32 clipped_motions; /* motions the console reads past the end of the file (see above) */
} MtaFileInfo;

/* Checks the ".mta" file `file` of `size` bytes and returns the bytes its native list needs (0 when the file is
 * malformed: a count, offset or name outside the file, or a native list of more than 256 MB). `info` (may be NULL)
 * receives the details. */
u32 mta_file_measure(const void* file, u32 size, MtaFileInfo* info);

/* Builds the native list of the ".mta" file `file` of `size` bytes in `dst` (`dst_size` bytes, at least what
 * mta_file_measure returned, aligned to 8 bytes). The list does not point into the file; its `heap` is -1 and
 * it is not relocated (count without MOT_NAME_LIST_RELOCATED). Returns NULL when the file is malformed or
 * `dst_size` is too small. */
MotNameList* mta_file_build(void* dst, u32 dst_size, const void* file, u32 size);

#endif
