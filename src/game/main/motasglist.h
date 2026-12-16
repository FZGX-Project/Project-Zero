/* motasglist.h - motasglist.c of main.rel: skeleton-animated models and motion assignment lists.
 * - MotModel: the bones of a ".skl" skeleton file posed from the key-frame motions of a ".mta" motion
 *   file, with blending between motions, mirroring (a bone takes the keys of another one) and two-bone
 *   IK chains. The pilot models of rob.c (one MotModel per motion slot: SelCarMotion), the scene objects
 *   of background.c and the drivers (driver.c) use them.
 * - MotAsgList: a "<pilot>_common.mal" file that drives the hand, face, lip and prop motions of a pilot
 *   model from the keys of its body motion (SelCar.mal).
 * The ".mta" motion files are converted into native structures when they are loaded (main/mta_file.h,
 * mot_mta_load); the ".skl" and ".mal" files stay big-endian in memory (see motasglist.c). */
/* Subsystem document: docs/game/pilots.md */
#ifndef FZGX_MAIN_MOTASGLIST_H
#define FZGX_MAIN_MOTASGLIST_H

#define UNIT_main_rel_motasglist

#include "game.h"
#include "main/mta_file.h" /* MotNameList, MotMotion, MotKey: the native ".mta" motion files */

/* ------------------------------------------------------------------------------------------------
 * Skeleton-animated models
 * --------------------------------------------------------------------------------------------- */

/* Key-frame channels of a bone (MotBone.key_num / keys / key_cur): scale x, y, z; rotation x, y, z
 * (degrees); translation x, y, z. Each group is followed by the same three channels of the previous
 * motion, kept while a motion change cross-fades (MOT_BLEND_CROSSFADE). */
#define MOT_CH_SCALE 0
#define MOT_CH_ROT 6
#define MOT_CH_POS 12
#define MOT_CH_PREV 3 /* offset of the previous motion's channels */
#define MOT_CH_NUM 18

/* Mirroring of a bone (MotModel.mirror table, one per bone; set with main_rel 0x426AC, used while
 * MOT_MODEL_MIRROR is set): the bone takes the keys of bone `bone` with some axes negated and an extra
 * rotation. */
typedef struct MotMirror {
    /* 0x0 */ u8 flags; /* MOT_MIRROR_* */
    /* 0x1 */ s8 rot_x; /* extra rotation in steps of 45 degrees */
    /* 0x2 */ s8 rot_y;
    /* 0x3 */ s8 rot_z;
    /* 0x4 */ u16 bone; /* the bone whose keys this bone takes */
    /* 0x6 */ u8 unused_6[2]; /* not used by the game (rob.c's mirror table holds 0) */
} MotMirror; /* size = 0x8 */
#define MOT_MIRROR_NEG_POS_X 0x01
#define MOT_MIRROR_NEG_POS_Y 0x02
#define MOT_MIRROR_NEG_POS_Z 0x04
#define MOT_MIRROR_NEG_ROT_X 0x08
#define MOT_MIRROR_NEG_ROT_Y 0x10
#define MOT_MIRROR_NEG_ROT_Z 0x20
#define MOT_MIRROR_OWN_KEYS 0x40 /* the bone keeps its own keys */

/* One bone of a MotModel (MotModel.bones; main_rel 0x4247C sets them up from the ".skl" file).
 * Natively the pointers are 8 bytes, so the offsets from 0xD0 on differ from the console layout. */
typedef struct MotBone {
    /* 0x000 */ const char* name; /* in the ".skl" file */
    /* 0x004 */ u16 flags;        /* MOT_BONE_* (".skl" file) */
    /* 0x006 */ u16 parent;       /* index of the parent bone (0xFFFF: none) */
    /* 0x008 */ Vec offset;       /* position in the parent bone (".skl" file) */
    /* 0x014 */ union { /* one member: kept a union so the generated code stays the same (see SelCar) */
        f32 length; /* |offset| */
    };
    /* 0x018 */ Vec offset_base; /* `offset` as loaded (MOT_MODEL_BASE_POSE) */
    /* 0x024 */ f32 length_scale; /* 1.0f; scales `length` under MOT_MODEL_BASE_POSE */
    /* 0x028 */ Mtx rest_mtx;     /* rotation from the first quaternion of the ".skl" file, applied before the keys */
    /* 0x058 */ Mtx rest_rot_mtx; /* rotation from the second quaternion, used when the motion has no rotation keys */
    /* 0x088 */ Mtx mtx;          /* the posed bone (model space) */
    /* 0x0B8 */ Vec scale;        /* the posed scale (times the parent's) */
    /* 0x0C4 */ Vec pos;          /* the posed position (with a parent and not an IK chain end: in the parent bone) */
    /* 0x0D0 */ const MotMirror* mirror; /* this bone's entry of MotModel.mirror (main_rel 0x426AC) */
    /* 0x0D4 */ u16 key_num[MOT_CH_NUM];  /* keys of each channel (0: the channel is not animated) */
    /* 0x0F8 */ u16 key_cur[MOT_CH_NUM];  /* reset with every motion change, not used otherwise */
    /* 0x11C */ const MotKey* keys[MOT_CH_NUM]; /* the keys of each channel (MotChannel.keys of the motion) */
    /* 0x164 */ Quaternion saved_rot; /* the pose the blending starts from */
    /* 0x174 */ Vec saved_scale;
    /* 0x180 */ Vec saved_pos;
} MotBone; /* size = 0x18C (console) */

/* MotBone.flags */
#define MOT_BONE_IK 0x0001          /* end of an IK chain: placed by its translation keys, the chain bends to reach it */
#define MOT_BONE_IK_ROOT 0x0002     /* an IK chain ends at this bone */
#define MOT_BONE_NO_ROT 0x0004      /* posed from an identity 3 x 3 part, not the parent's matrix; parent_scale 1 */
#define MOT_BONE_IK_BEND 0x0008     /* the middle joint of the IK chain bends the other way */
#define MOT_BONE_ALONG_X 0x0010     /* blended at `length` along the parent's X axis */
#define MOT_BONE_BLEND_POS 0x0040   /* the blending interpolates its position from the saved one */
#define MOT_BONE_IK_OFF 0x0100      /* the motion rotates the chain itself: no IK (main_rel 0x4270C) */

/* A frame range of a motion (main_rel 0x4270C; NULL: the whole motion). */
typedef struct MotRange {
    /* 0x0 */ u16 unk_0;
    /* 0x2 */ u16 start; /* first frame */
    /* 0x4 */ u16 end;   /* last frame (used only if not above the current end) */
    /* 0x6 */ u16 loop;  /* frame the playback loops back to */
} MotRange;

/* Playback of a motion (MotModel.play; main_rel 0x43264 advances it). */
typedef struct MotPlay {
    /* 0x00 */ u16 flags; /* MOT_PLAY_* */
    /* 0x02 */ u16 start; /* first frame (after a loop: the loop frame) */
    /* 0x04 */ u16 end;   /* last frame */
    /* 0x06 */ u16 loop;  /* frame the playback loops back to */
    /* 0x08 */ f32 speed; /* frames per step (1.0f) */
    /* 0x0C */ f32 frame; /* current frame */
    /* 0x10 */ f32 length; /* frames of the motion */
    /* 0x14 */ u16 loops;  /* times the playback looped */
    /* 0x16 */ u8 pad_16[2];
} MotPlay; /* size = 0x18 */

/* MotPlay.flags */
#define MOT_PLAY_ONCE 0x1    /* stop at the ends instead of looping */
#define MOT_PLAY_STOPPED 0x2 /* reached an end (MOT_PLAY_ONCE) */
#define MOT_PLAY_LOOPED 0x4  /* looped in the last step */

/* A skeleton-animated model (main_rel 0x4247C sets it up; its bones follow it in the same block). rob.c
 * calls it SelCarMotion (archive.h). Field names used by other units before this unit was decompiled are
 * kept as aliases (anonymous unions). */
typedef struct MotModel {
    /* 0x00 */ u16 bone_num;
    /* 0x02 */ u16 state;  /* MOT_MODEL_* */
    /* 0x04 */ f32 speed;  /* steps per update (1.0f) */
    /* 0x08 */ MotBone* bones;
    /* 0x0C */ Vec scale;    /* scale of the whole model (1.0f) */
    /* 0x18 */ Vec root_pos; /* position of bone 0 after the last pose */
    /* 0x24 */ union { /* one member: kept a union so the generated code stays the same (see SelCar) */
        const struct MotNameList* motions; /* the ".mta" motion list (main_rel 0x426E4): its names and motions */
    };
    /* 0x28 */ f32 blend_step;   /* blend step: counts the frames of a motion change up to blend_length (rob.c's lip
                                    sync sets it around posing the lip motion) */
    /* 0x2C */ f32 blend_length; /* blend length of the motion change in frames (0: no blending) */
    /* 0x30 */ Vec blend_root; /* root position when the motion change started */
    /* 0x3C */ const MotMirror* mirror; /* one entry per bone (main_rel 0x426AC) */
    /* 0x40 */ union {
        MotPlay play; /* the motion playing */
        struct {      /* port: rob.c's / accessory.c's / interview.c's names of the same fields */
            u16 flags;      /* = play.flags */
            u16 start;      /* = play.start */
            u16 end;        /* = play.end */
            u16 loop;       /* = play.loop */
            f32 frame_prev; /* = play.speed (accessory.c 0x107C74 compares it with the frame) */
            union { /* one member: kept a union so the generated code stays the same (see SelCar) */
                f32 frame;  /* = play.frame */
            };
            f32 frame_end; /* = play.length */
        };
    };
    /* 0x58 */ MotPlay play_prev; /* the motion faded out of (MOT_BLEND_CROSSFADE) */
} MotModel; /* size = 0x70 (console) */

/* MotModel.state */
#define MOT_MODEL_BLEND 0x0001      /* cross-fading from play_prev (pose both motions) */
#define MOT_MODEL_MIRROR 0x0002     /* pose with the mirror table */
#define MOT_MODEL_STOPPED 0x0004    /* the motion reached its end (MOT_PLAY_STOPPED after the last update) */
#define MOT_MODEL_BASE_POSE 0x0008  /* blend positions from the loaded offsets */
#define MOT_MODEL_NO_ADVANCE 0x0010 /* main_rel 0x42E74 does not advance the playback */
#define MOT_MODEL_KEEP_ROOT_X 0x0020 /* no blending of the root position on x */
#define MOT_MODEL_KEEP_ROOT_Y 0x0040
#define MOT_MODEL_KEEP_ROOT_Z 0x0080
#define MOT_MODEL_FRESH 0x0100      /* not posed since set up: a motion change does not blend */
#define MOT_MODEL_BLEND_LOCAL 0x0200 /* blend rotations relative to the parent bone */
#define MOT_MODEL_BLEND_EASE 0x0400  /* ease the blend weight with a sine */
#define MOT_MODEL_BLEND_EASE2 0x0800 /* ... squared */

/* Flags of a motion change with blending (main_rel 0x42AD0). */
#define MOT_BLEND_KEEP_PHASE 0x01 /* start the new motion at the same relative position */
#define MOT_BLEND_CROSSFADE 0x02  /* keep playing the old motion while fading (else fade from the last pose) */
#define MOT_BLEND_KEEP_ROOT_X 0x04
#define MOT_BLEND_KEEP_ROOT_Y 0x08
#define MOT_BLEND_KEEP_ROOT_Z 0x10
#define MOT_BLEND_EASE 0x20
#define MOT_BLEND_LOCAL 0x40
#define MOT_BLEND_EASE2 0x80

/* ------------------------------------------------------------------------------------------------
 * Motion assignment lists (".mal")
 * --------------------------------------------------------------------------------------------- */

/* What main_rel 0x41E34 reports about one channel of a MotAsgList (rob.c keeps the last report per
 * motion slot in SelCarAnim.state and restarts the slot's motion when it changes). */
typedef struct MotAsgState {
    /* 0x0 */ u16 motion_prev; /* motion of the previous key of the channel */
    /* 0x2 */ u16 motion;      /* motion of the next key (1-based; 0: none) */
    /* 0x4 */ f32 t;           /* position between the two keys (0..1), or the frame to pose */
    /* 0x8 */ u16 flags;       /* the next key's flags; bit 0x2: play the motion instead of posing frame `t` */
    /* 0xA */ u16 unk_A;       /* not written by main_rel 0x41E34 */
} MotAsgState; /* size = 0xC */

/* A key of a MotAsgList channel (the ".mal" file's keys, converted to native byte order by main_rel
 * 0x41518; the per-channel copies MotAsgList.keys_prev / keys_next). */
typedef struct MotAsgKey {
    /* 0x0 */ u16 flags;  /* bit 0x4 (keys_prev): keep the previous key */
    /* 0x2 */ u16 frame;  /* frame of the driving (body) motion */
    /* 0x4 */ s16 value;  /* position or frame to pose, times 10000 (when both keys have the same motion) */
    /* 0x6 */ u8 channel; /* channel of the key */
    /* 0x7 */ u8 unused_7; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x8 */ u32 motion; /* in the file: offset of the motion name in MotAsgList.strings; main_rel 0x41F58
                             replaces it with the motion's number */
    /* 0xC */ u16 left;   /* key tree (when not MOT_ASG_LIST_FILE): keys of earlier frames (0xFFFF: none) */
    /* 0xE */ u16 right;  /* keys of the same or later frames */
} MotAsgKey; /* size = 0x10 */

/* The keys of one channel of a track (MotAsgTrack.chans). */
typedef struct MotAsgChan {
    /* 0x0 */ u8 unused_0; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x1 */ u8 count; /* keys */
    /* 0x2 */ u16 first; /* the first key (MotAsgList.keys index; the tree root when not MOT_ASG_LIST_FILE) */
} MotAsgChan; /* size = 0x4 */

/* A track of a MotAsgList: the keys that go with one motion of the driving model. */
typedef struct MotAsgTrack {
    /* 0x00 */ u16 unused_00; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x02 */ u16 motion; /* number of the track's motion in the driving model's motion list (main_rel 0x41C18) */
    /* 0x04 */ u8 unused_04; /* as unused_00 */
    /* 0x05 */ u8 unused_05; /* as unused_00 */
    /* 0x06 */ u16 unused_06; /* as unused_00 */
    /* 0x08 */ u16 unused_08; /* as unused_00 */
    /* 0x0A */ u16 unused_0A; /* as unused_00 */
    /* 0x0C */ u16 unused_0C; /* as unused_00 */
    /* 0x0E */ u16 unused_0E; /* as unused_00 */
    /* 0x10 */ u16 unused_10; /* not used by the game; motasglist.c's .mal reader sets it to 0 */
    /* 0x12 */ u8 pad_12[2];
    /* 0x14 */ f32 unused_14; /* as unused_00 */
    /* 0x18 */ f32 unused_18; /* as unused_00 */
    /* 0x1C */ u32 name; /* offset of the motion name in MotAsgList.strings */
    /* 0x20 */ u32 unused_20; /* as unused_00 */
    /* 0x24 */ u32 unused_24; /* as unused_00 */
    /* 0x28 */ MotAsgChan* chans; /* per channel (MotAsgList.channel_num) */
    /* 0x2C */ u32 unused_2C; /* as unused_10 */
    /* 0x30 */ struct MotAsgTrack* next; /* when not MOT_ASG_LIST_ARRAY */
} MotAsgTrack; /* size = 0x34 (console) */

/* An entry of a MotAsgList's entry tables. */
typedef struct MotAsgEntry {
    /* 0x0 */ const char* name;
    /* 0x4 */ MotAsgTrack* tracks; /* array (MOT_ASG_LIST_ARRAY) or list */
    /* 0x8 */ u16 track_num;
    /* 0xA */ u16 track_cur; /* the current track (rob.c: the channel (main_rel 0x97174) of the body motion that just
                            started) */
} MotAsgEntry; /* size = 0xC (console) */

/* A motion assignment list: the "<pilot>_common.mal" file of a pilot model built by main_rel 0x41518;
 * it drives the hand, face, lip and prop motions of the model from the keys of the body motion
 * (SelCar.mal). Its current entry `entry_cur` is entries[entry_cur] while it is below entry_num, otherwise
 * entries_ext[entry_cur - entries_ext_base]. */
typedef struct MotAsgList {
    /* 0x00 */ u8 pilot_model; /* rob 0x967A8: the pilot model; not read by the game */
    /* 0x01 */ u8 channel_num;
    /* 0x02 */ u16 flags;     /* MOT_ASG_LIST_* */
    /* 0x04 */ const struct MotNameList* motions; /* the driving model's motion names (main_rel 0x41C18) */
    /* 0x08 */ MotModel* drive_model; /* the model whose motion drives the list (the pilot's body) */
    /* 0x0C */ MotAsgTrack* tracks; /* array (MOT_ASG_LIST_ARRAY) or list */
    /* 0x10 */ u16 track_num;
    /* 0x12 */ u16 entry_cur;  /* index of the current entry */
    /* 0x14 */ const char* strings; /* the names (in the file) */
    /* 0x18 */ u32 unused_18; /* not used by the game; motasglist.c's .mal reader copies it */
    /* 0x1C */ const void* skl; /* rob 0x967A8: the driving model's ".skl" file (rob 0x968FC clears it before
                                     destroying the list) */
    /* 0x20 */ MotAsgKey* keys;
    /* 0x24 */ u16 key_num;
    /* 0x26 */ u8 entry_num;  /* entries in `entries` */
    /* 0x27 */ u8 entry_ext_num;
    /* 0x28 */ MotAsgEntry* entries;
    /* 0x2C */ MotAsgKey* keys_prev; /* per channel: the key at or before the driving frame */
    /* 0x30 */ MotAsgKey* keys_next; /* per channel: the key after it */
    /* 0x34 */ MotAsgEntry* entries_ext;
    /* 0x38 */ MotAsgTrack* tracks_ext;
    /* 0x3C */ MotAsgKey* keys_ext; /* the keys of the entries_ext tracks */
    /* 0x40 */ const char* strings_ext;
    /* 0x44 */ u32 unused_44; /* not used by the game; motasglist.c's .mal reader sets it to 0 */
    /* 0x48 */ u16 unk_48;
    /* 0x4A */ u16 key_ext_num;
    /* 0x4C */ u8 entries_ext_base; /* index of entries_ext[0] */
    /* 0x4D */ u8 unused_4D[0x13]; /* not used by the game */
    /* port: native copy of the file's channel table (main_rel 0x41518 converts it from big-endian) */
    MotAsgChan* port_chans;
} MotAsgList; /* size = 0x60 (console) */

/* MotAsgList.flags */
#define MOT_ASG_LIST_ARRAY 0x1    /* tracks are arrays (else linked lists) */
#define MOT_ASG_LIST_MODEL_REF 0x2 /* drive_model is not owned (not freed with the list) */
#define MOT_ASG_LIST_FILE 0x4     /* the tables are the file's (not freed; keys searched in order) */

/* ------------------------------------------------------------------------------------------------
 * Functions
 * --------------------------------------------------------------------------------------------- */

MotAsgList* mot_asg_list_create(const void* file);
void mot_asg_list_destroy(MotAsgList* mal);
MotAsgTrack* mot_asg_list_get_track(MotAsgList* mal, s32 entry, s32 track);
MotAsgEntry* mot_asg_list_get_entry(MotAsgList* mal, s32 entry);
void mot_asg_list_set_motions(MotAsgList* mal, const struct MotNameList* motions);
void mot_asg_list_update(MotAsgList* mal);
void mot_asg_list_get_state(MotAsgList* mal, s32 channel, MotAsgState* state);
void mot_asg_list_resolve_motions(MotAsgList* mal, s32 channel, s32 (*resolve)(void* arg, const char* name), void* arg);
void mot_model_init(MotModel* mot, MotBone* bones, const void* skl);
void mot_model_set_mirror(MotModel* mot, const MotMirror* mirror);
void mot_model_set_motions(MotModel* mot, const struct MotNameList* mta);
void mot_model_set_motion(MotModel* mot, const MotRange* range, u16 index);
void mot_model_blend_motion(MotModel* mot, const MotRange* range, u16 index, u16 frames, u16 flags);
void mot_model_update(MotModel* mot);
void mot_model_pose_between(MotModel* mot, u16 frame_a, u16 frame_b, f32 t);
void mot_model_bone_turn_to(MotModel* mot, u16 bone, const Vec* target);
void mot_mtxA_aim_x(const Vec* dir);
void mot_mtxA_turn_x_to(const Vec* dir);

/* port: the native motion lists of the ".mta" files (main/mta_file.h), one block of a game heap each */
MotNameList* mot_mta_load(const void* file, u32 size);
void mot_mta_free(const MotNameList* list);

#endif
