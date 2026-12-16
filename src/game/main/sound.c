/* sound.c - the game's sound front end (main.rel): audio library / driver start-up and recovery, the
 * music streams, the sound effect packs of the modes and the race sound events. See sound.h. */
/* Subsystem document: docs/game/sound.md */
/* clang-format off */
#include "game.h"
#include "main/sound.h"
#include "dolphin/ai.h"
#include "dolphin/ar.h"
#include "dolphin/arq.h"
#include "dolphin/ax.h"
#include "dolphin/axart.h"
#include "dolphin/axfx.h"
#include "dolphin/mix.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/sasnd.h"
#include "dol/sasnd_se.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/car.h"
#include "main/game_c.h"
#include "main/reset.h"
#include "main/sel_static_disp.h"
#include "main/camera.h"
#include "main/ghost.h"
#include "main/replay.h"
/* clang-format on */

/* ---- .data ------------------------------------------------------------------------------------ */

/* s_sound_bgm_files (s_sound_bgm_files; strings 0x2CD30-0x2D7B7): the music files by music id. */
static const char* s_sound_bgm_files[SOUND_BGM_NUM] = {
    /* 0x00 */ "/snd/adx_bgm/adv_ac.adx",
    /* 0x01 */ "/snd/adx_bgm/adv_gc.adx",
    /* 0x02 */ "/snd/adx_bgm/bblue.adx",
    /* 0x03 */ "/snd/adx_bgm/cardcheck.adx",
    /* 0x04 */ "/snd/adx_bgm/casino.adx",
    /* 0x05 */ "/snd/adx_bgm/casino_b.adx",
    /* 0x06 */ "/snd/adx_bgm/course_view.adx",
    /* 0x07 */ "/snd/adx_bgm/course_view_ac.adx",
    /* 0x08 */ "/snd/adx_bgm/customize.adx",
    /* 0x09 */ "/snd/adx_bgm/elev.adx",
    /* 0x0A */ "/snd/adx_bgm/elev_b.adx",
    /* 0x0B */ "/snd/adx_bgm/fire.adx",
    /* 0x0C */ "/snd/adx_bgm/fire_b.adx",
    /* 0x0D */ "/snd/adx_bgm/forest.adx",
    /* 0x0E */ "/snd/adx_bgm/forest_b.adx",
    /* 0x0F */ "/snd/adx_bgm/garage.adx",
    /* 0x10 */ "/snd/adx_bgm/goal.adx",
    /* 0x11 */ "/snd/adx_bgm/hyosho_ac.adx",
    /* 0x12 */ "/snd/adx_bgm/interview.adx",
    /* 0x13 */ "/snd/adx_bgm/interview_out.adx",
    /* 0x14 */ "/snd/adx_bgm/lightning.adx",
    /* 0x15 */ "/snd/adx_bgm/lightning_b.adx",
    /* 0x16 */ "/snd/adx_bgm/meteor.adx",
    /* 0x17 */ "/snd/adx_bgm/meteor_b.adx",
    /* 0x18 */ "/snd/adx_bgm/missionclear.adx",
    /* 0x19 */ "/snd/adx_bgm/mutecity.adx",
    /* 0x1A */ "/snd/adx_bgm/mutecity_b.adx",
    /* 0x1B */ "/snd/adx_bgm/ocean.adx",
    /* 0x1C */ "/snd/adx_bgm/ocean_b.adx",
    /* 0x1D */ "/snd/adx_bgm/openflag.adx",
    /* 0x1E */ "/snd/adx_bgm/over.adx",
    /* 0x1F */ "/snd/adx_bgm/point.adx",
    /* 0x20 */ "/snd/adx_bgm/profile.adx",
    /* 0x21 */ "/snd/adx_bgm/ptown.adx",
    /* 0x22 */ "/snd/adx_bgm/ptown_b.adx",
    /* 0x23 */ "/snd/adx_bgm/rainbow.adx",
    /* 0x24 */ "/snd/adx_bgm/rainbow_b.adx",
    /* 0x25 */ "/snd/adx_bgm/redcanyon.adx",
    /* 0x26 */ "/snd/adx_bgm/replay.adx",
    /* 0x27 */ "/snd/adx_bgm/retire.adx",
    /* 0x28 */ "/snd/adx_bgm/roll.adx",
    /* 0x29 */ "/snd/adx_bgm/sand.adx",
    /* 0x2A */ "/snd/adx_bgm/sand_b.adx",
    /* 0x2B */ "/snd/adx_bgm/secret_bb.adx",
    /* 0x2C */ "/snd/adx_bgm/secret_mc.adx",
    /* 0x2D */ "/snd/adx_bgm/selector.adx",
    /* 0x2E */ "/snd/adx_bgm/selector_yobi.adx",
    /* 0x2F */ "/snd/adx_bgm/story7.adx",
    /* 0x30 */ "/snd/adx_bgm/story9.adx",
    /* 0x31 */ "/snd/adx_bgm/storyend.adx",
    /* 0x32 */ "/snd/adx_bgm/tower.adx",
    /* 0x33 */ "/snd/adx_bgm/tower_b.adx",
    /* 0x34 */ "/snd/adx_bgm/tutorial.adx",
    /* 0x35 */ "/snd/adx_bgm/winingrun.adx",
    /* 0x36 */ "/snd/adx_bgm/yobi1.adx",
    /* 0x37 */ "/snd/adx_bgm/yobi2.adx",
    /* 0x38 */ "/snd/char_bgm/antonio_t.adx",
    /* 0x39 */ "/snd/char_bgm/arbingordon_t.adx",
    /* 0x3A */ "/snd/char_bgm/arrowm_t.adx",
    /* 0x3B */ "/snd/char_bgm/arrows_t.adx",
    /* 0x3C */ "/snd/char_bgm/baba_t.adx",
    /* 0x3D */ "/snd/char_bgm/beastman_t.adx",
    /* 0x3E */ "/snd/char_bgm/billy_t.adx",
    /* 0x3F */ "/snd/char_bgm/biorex_t.adx",
    /* 0x40 */ "/snd/char_bgm/blackshadow_t.adx",
    /* 0x41 */ "/snd/char_bgm/bloodfalcon_t.adx",
    /* 0x42 */ "/snd/char_bgm/captainfalcon_t.adx",
    /* 0x43 */ "/snd/char_bgm/clash_t.adx",
    /* 0x44 */ "/snd/char_bgm/daigoroh_t.adx",
    /* 0x45 */ "/snd/char_bgm/daisangen_t.adx",
    /* 0x46 */ "/snd/char_bgm/deathbone_t.adx",
    /* 0x47 */ "/snd/char_bgm/digiboy_t.adx",
    /* 0x48 */ "/snd/char_bgm/don_t.adx",
    /* 0x49 */ "/snd/char_bgm/draq_t.adx",
    /* 0x4A */ "/snd/char_bgm/ead_t.adx",
    /* 0x4B */ "/snd/char_bgm/gazelle_t.adx",
    /* 0x4C */ "/snd/char_bgm/gommer_t.adx",
    /* 0x4D */ "/snd/char_bgm/jacklevin_t.adx",
    /* 0x4E */ "/snd/char_bgm/jamesmcloud_t.adx",
    /* 0x4F */ "/snd/char_bgm/jodysummer_t.adx",
    /* 0x50 */ "/snd/char_bgm/kate_t.adx",
    /* 0x51 */ "/snd/char_bgm/leon_t.adx",
    /* 0x52 */ "/snd/char_bgm/lily_t.adx",
    /* 0x53 */ "/snd/char_bgm/michaelchain_t.adx",
    /* 0x54 */ "/snd/char_bgm/octman_t.adx",
    /* 0x55 */ "/snd/char_bgm/pico_t.adx",
    /* 0x56 */ "/snd/char_bgm/pj_t.adx",
    /* 0x57 */ "/snd/char_bgm/prisia_t.adx",
    /* 0x58 */ "/snd/char_bgm/qqq_t.adx",
    /* 0x59 */ "/snd/char_bgm/rogerbuster_t.adx",
    /* 0x5A */ "/snd/char_bgm/samuraigoroh_t.adx",
    /* 0x5B */ "/snd/char_bgm/sharock_t.adx",
    /* 0x5C */ "/snd/char_bgm/silverneelsen_t.adx",
    /* 0x5D */ "/snd/char_bgm/spade_t.adx",
    /* 0x5E */ "/snd/char_bgm/stewart_t.adx",
    /* 0x5F */ "/snd/char_bgm/tanaka_t.adx",
    /* 0x60 */ "/snd/char_bgm/zoda_t.adx",
};

/* s_sound_bgm_volumes (s_sound_bgm_volumes): output volume of each music (0.1 dB, ADXT_SetOutVol). */
static s16 s_sound_bgm_volumes[SOUND_BGM_NUM] = {
    -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -75, -80, -80, -80, -80, -80, -80, -80,
    -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -40, -80, -80, -80, -80, -65, -65, -80, -80, -80,
    -80, -80, -80, -80, -80, -80, -80, -84, -80, 0,   -80, -80, -80, -80, -80, -80, -80, -80, -80, -80,
    -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80,
    -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80, -80,
};

/* g_sound_ahx_files (.data 0x32FD0; strings 0x2DA00-0x32FCE) */
const char* g_sound_ahx_files[SOUND_AHX_FILE_NUM] = {
#include "main/sound_ahx_files.inc"
};

/* s_sound_se_packs (s_sound_se_packs): the sound effect packs, loaded into the driver bank slot of
 * the same number by sound_se_pack_load. */
static const char* s_sound_se_packs[4] = {
    "/snd/normal_se/PACK0.bin",
    "/snd/normal_se/PACK1.bin",
    "/snd/normal_se/PACK2.bin",
    "/snd/normal_se/PACK3.bin",
};

/* ---- .rodata ---------------------------------------------------------------------------------- */

/* s_sound_pilot_bgm (s_sound_pilot_bgm): the theme music of each pilot (machine id 0..0x28). */
static const s8 s_sound_pilot_bgm[41] = {
    0x4B, 0x4F, 0x5E, 0x3C, 0x5A, 0x55, 0x42, 0x54, 0x4A, 0x4E, 0x3E, 0x50, 0x60, 0x4D,
    0x3F, 0x39, 0x38, 0x3D, 0x51, 0x3B, 0x3A, 0x4C, 0x5C, 0x53, 0x41, 0x5F, 0x49, 0x59,
    0x43, 0x40, 0x46, 0x48, 0x47, 0x45, 0x5D, 0x44, 0x57, 0x52, 0x56, 0x58, 0x5B,
};

/* s_sound_pilot_seq (s_sound_pilot_seq): the driver sequence of each pilot (machine id 0..0x28),
 * as the sequence field (bits 8-15) of an 0xA8 message. */
static const s16 s_sound_pilot_seq[41] = {
    0x1600, 0x1500, 0x1200, 0x1700, 0x1400, 0x1300, 0x1000, 0x1800, 0x1A00, 0x2300, 0x1C00, 0x2700, 0x2400, 0x2200,
    0x1B00, 0x2E00, 0x2C00, 0x2B00, 0x2900, 0x2600, 0x2000, 0x1E00, 0x1D00, 0x2500, 0x2100, 0x1F00, 0x2A00, 0x2800,
    0x1900, 0x2D00, 0x2F00, 0x1100, 0x3100, 0x3200, 0x3300, 0x3400, 0x3500, 0x3600, 0x3700, 0x3800, 0x3000,
};

/* s_sound_course_bgm (s_sound_course_bgm): the music of each course (0..0x2D), -1: one of
 * s_sound_random_bgm. */
static const s8 s_sound_course_bgm[46] = {
    0x29, 0x19, 0x19, 0x19, 0x19, 0x32, 0x21, 0x21, 0x14, 0x14, 0x0D, 0x0D, 0x14, 0x21, 0x1B, 0x0B,
    0x04, 0x0B, 0x0B, 0x16, 0x16, 0x32, -1,   0x14, 0x09, 0x29, 0x29, 0x1B, 0x23, 0x04, -1,   0x32,
    0x16, 0x21, 0x14, 0x0D, 0x19, 0x19, 0x25, 0x04, 0x02, 0x14, 0x2F, 0x19, 0x30, 0x23,
};

/* s_sound_random_bgm (s_sound_random_bgm): the musics courses without their own one cycle through. */
static const u8 s_sound_random_bgm[6] = {0x1B, 0x21, 0x14, 0x0B, 0x02, 0x0D};

/* The final-lap music of a course and the driver sequence whose marker switches to it. */
typedef struct SoundFinalLap {
    /* 0x0 */ s8 bgm; /* -1: none */
    /* 0x2 */ s16 seq;
} SoundFinalLap; /* size = 0x4 */

/* s_sound_final_lap (s_sound_final_lap): by course (0..0x2D). */
static const SoundFinalLap s_sound_final_lap[46] = {
    {0x2A, 0x0A00}, {0x1A, 0x0600}, {0x1A, 0x0600}, {0x1A, 0x0600}, {0x1A, 0x0600}, {0x33, 0x0400}, {0x22, 0x0800},
    {0x22, 0x0800}, {0x15, 0x0700}, {0x15, 0x0700}, {0x0E, 0x0900}, {0x0E, 0x0900}, {0x15, 0x0700}, {0x22, 0x0800},
    {0x1C, 0x0D00}, {0x0C, 0x0C00}, {0x05, 0x0F00}, {0x0C, 0x0C00}, {0x0C, 0x0C00}, {0x17, 0x0500}, {0x17, 0x0500},
    {0x33, 0x0400}, {-1, -1},       {0x15, 0x0700}, {0x0A, 0x0E00}, {0x2A, 0x0A00}, {0x2A, 0x0A00}, {0x1C, 0x0D00},
    {0x24, 0x0B00}, {0x05, 0x0F00}, {-1, -1},       {0x33, 0x0400}, {0x17, 0x0500}, {0x22, 0x0800}, {0x15, 0x0700},
    {0x0E, 0x0900}, {0x1A, 0x0600}, {0x1A, 0x0600}, {-1, -1},       {0x05, 0x0F00}, {-1, -1},       {-1, -1},
    {-1, -1},       {0x1A, 0x0600}, {-1, -1},       {0x24, 0x0B00},
};

/* s_sound_machine_se (s_sound_machine_se): the noise of each machine (id 0..0x28) for
 * sound_car_machine_se. */
static const u32 s_sound_machine_se[41] = {
    0xA9080F00, 0xA9080600, 0xA9080200, 0xA9080800, 0xA9080400, 0xA9080300, 0xA9080000, 0xA9080900, 0xA9080B00,
    0xA9081200, 0xA9081A00, 0xA9081100, 0xA9081300, 0xA9081B00, 0xA9080C00, 0xA9081C00, 0xA9080500, 0xA9080D00,
    0xA9081900, 0xA9081500, 0xA9081600, 0xA9080E00, 0xA9081000, 0xA9081400, 0xA9080100, 0xA9080700, 0xA9081800,
    0xA9081700, 0xA9080A00, 0xA9081D00, 0xA9080000, 0xA9081F00, 0xA9082000, 0xA9082100, 0xA9082200, 0xA9082300,
    0xA9082400, 0xA9082500, 0xA9082600, 0xA9082800, 0xA9082700,
};

/* s_sound_custom_se (s_sound_custom_se): the noise of a custom machine, by SelPartInfo.grade_class / 2 of
 * its part. */
static const u32 s_sound_custom_se[5] = {0xA9082D00, 0xA9082C00, 0xA9082B00, 0xA9082A00, 0xA9082900};

/* s_sound_pilot_voices (s_sound_pilot_voices): two voice messages of each pilot (machine id 0..0x28):
 * [0] on the machine select (sound_pilot_voice_select), [1] in the pilot points screen
 * (sound_pilot_voice_point). */
static const u32 s_sound_pilot_voices[41][2] = {
    {0xA9130F00, 0xA9141A00}, {0xA9131000, 0xA9141100}, {0xA9130100, 0xA9140200}, {0xA9131100, 0xA9141300},
    {0xA9130300, 0xA9140F00}, {0xA9130200, 0xA9140300}, {0xA9130000, 0xA9140000}, {0xA9131200, 0xA9141400},
    {0xA9131300, 0xA9141600}, {0xA9131400, 0xA9141D00}, {0xA9131500, 0xA9142400}, {0xA9131600, 0xA9141C00},
    {0xA9131700, 0xA9141E00}, {0xA9131800, 0xA9142600}, {0xA9131900, 0xA9141700}, {0xA9131A00, 0xA9142700},
    {0xA9131B00, 0xA9141000}, {0xA9131C00, 0xA9141800}, {0xA9131D00, 0xA9142300}, {0xA9131E00, 0xA9141F00},
    {0xA9131F00, 0xA9142000}, {0xA9132000, 0xA9141900}, {0xA9132100, 0xA9141B00}, {0xA9132200, 0xA9142500},
    {0xA9132300, 0xA9140100}, {0xA9132400, 0xA9141200}, {0xA9132500, 0xA9142200}, {0xA9132600, 0xA9142100},
    {0xA9132700, 0xA9141500}, {0xA9132800, 0xA9142800}, {0xA9130E00, 0xA9140E00}, {0xA9130D00, 0xA9140A00},
    {0xA9130700, 0xA9140800}, {0xA9130900, 0xA9140900}, {0xA9130B00, 0xA9140B00}, {0xA9130800, 0xA9140700},
    {0xA9130500, 0xA9140500}, {0xA9130A00, 0xA9140D00}, {0xA9130C00, 0xA9140C00}, {0xA9130600, 0xA9140600},
    {0xA9130400, 0xA9140400},
};

/* s_sound_sel_voices (s_sound_sel_voices): voices of the sel module (sound_sel_voice). */
#define SOUND_SEL_VOICE_NUM 6
static const u32 s_sound_sel_voices[SOUND_SEL_VOICE_NUM] = {
    0xA9020000, 0xA9020200, 0xA9020500, 0xA9020700, 0xA9020A00, 0xA9020800,
};

/* s_sound_rank_voices (s_sound_rank_voices): the announcer's ranks, indexed by the argument of
 * sound_rank_voice (0..29). */
#define SOUND_RANK_VOICE_NUM 30
static const u32 s_sound_rank_voices[SOUND_RANK_VOICE_NUM] = {
    0xA9062300, 0xA9062400, 0xA9062500, 0xA9062600, 0xA9062700, 0xA9062800, 0xA9062900, 0xA9062A00,
    0xA9062B00, 0xA9062C00, 0xA9062D00, 0xA9062E00, 0xA9062F00, 0xA9063000, 0xA9063100, 0xA9063200,
    0xA9063300, 0xA9063400, 0xA9063500, 0xA9063600, 0xA9063700, 0xA9063800, 0xA9063900, 0xA9063A00,
    0xA9063B00, 0xA9063C00, 0xA9063D00, 0xA9063E00, 0xA9063F00, 0xA9064000,
};

/* s_sound_number_voices (s_sound_number_voices): the numbers 1..30 (sound_number_voice). */
#define SOUND_NUMBER_VOICE_NUM 30
static const u32 s_sound_number_voices[SOUND_NUMBER_VOICE_NUM] = {
    0xA9070100, 0xA9070200, 0xA9070300, 0xA9070400, 0xA9070500, 0xA9070600, 0xA9070700, 0xA9070800,
    0xA9070900, 0xA9070A00, 0xA9070B00, 0xA9070C00, 0xA9070D00, 0xA9070E00, 0xA9070F00, 0xA9071000,
    0xA9071100, 0xA9071200, 0xA9071300, 0xA9071400, 0xA9071500, 0xA9071600, 0xA9071700, 0xA9071800,
    0xA9071900, 0xA9071A00, 0xA9071B00, 0xA9071C00, 0xA9071D00, 0xA9071E00,
};

/* s_sound_machine_cheer (s_sound_machine_cheer): effect of each machine id (0..0x28) for
 * sound_machine_cheer: 0xA9091E00, or 0xA9091F00 for six of them. */
#define SOUND_MACHINE_CHEER_NUM 41
static const u32 s_sound_machine_cheer[SOUND_MACHINE_CHEER_NUM] = {
    0xA9091E00, 0xA9091F00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00,
    0xA9091E00, 0xA9091E00, 0xA9091F00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00,
    0xA9091E00, 0xA9091E00, 0xA9091F00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00,
    0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00, 0xA9091E00,
    0xA9091F00, 0xA9091F00, 0xA9091E00, 0xA9091E00, 0xA9091E00,
};
/* The .rodata word after s_sound_machine_cheer (the bits of 250000.0f, sound_se_play_at), which
 * sound_machine_cheer reads for machine id 0x29. */
#define SOUND_MACHINE_CHEER_PAST_END 0x48742400u

/* ---- .bss (0x6EA98-0x6F51F; the code reaches it from one base address) --------------------------- */

#define SOUND_AX_PROFILE_NUM 32

u32 g_sound_unk_6EA98;                                      /* 0x6EA98: cleared by sound_init, never read */
static s32 s_sound_fx_saved_heap;                           /* 0x6EA9C: heap to restore after an AXFX allocation */
static OSTick s_sound_wait_tick;                            /* 0x6EAA0: start of sound_wait_ax_frame */
static volatile u8 s_sound_frame_pending;                   /* 0x6EAA4: cleared by the AX frame callback */
static u8 s_sound_restarting;                               /* 0x6EAA5: AX stopped answering, sound_restart runs */
static s8 s_sound_driver_running;                           /* 0x6EAA6: the AX frame callback updates the driver */
static u32 s_sound_aram_stack[2];                           /* 0x6EAA8: ARInit block stack */
static u8 s_sound_initialized;                              /* 0x6EAB0 */
u32 g_sound_bgm_flags;                                      /* 0x6EAB4 */
s16 g_sound_unk_6EAB8;                                      /* 0x6EAB8: cleared by sound_init / sound_restart */
static f32 s_sound_bgm_fade_step[SOUND_STREAM_NUM];         /* 0x6EABC: volume change per frame (0.1 dB) */
static u8 s_sound_bgm_id;                                   /* 0x6EAC4: music started last, SOUND_BGM_NONE */
u8 g_sound_unk_6EAC5;                                       /* 0x6EAC5: cleared by sound_init / sound_restart */
u8 g_sound_race_active;                                     /* 0x6EAC6 */
static u8* s_sound_main_area;                               /* 0x6EAC8: main memory of the driver (0x28000 bytes) */
static u32 s_sound_aram_area;                               /* 0x6EACC: ARAM of the driver (0x6BE000 bytes) */
SoundStreams* g_sound_streams;                              /* 0x6EAD0 */
static AXPROFILE s_sound_ax_profiles[SOUND_AX_PROFILE_NUM]; /* 0x6EAD8 */
static u8 s_sound_se_mute;                                  /* 0x6F1D8: no race effects (game_race_ended) */
static u32 s_sound_ax_voices;                               /* 0x6F1DC: AX voices of the last profiled frame */
static u8 s_sound_seq_marker;                               /* 0x6F1E0: driver command 0x24 seen this frame */
static u8 s_sound_seq_marker_latched;                       /* 0x6F1E1: driver command 0x24 seen, not consumed yet */
SoundPlayer g_sound_players[SOUND_PLAYER_NUM];              /* 0x6F1E4 */
static u8 s_sound_player_scrape_count[SOUND_PLAYER_NUM];    /* 0x6F234: scraping contact points last counted */
u8 g_sound_countdown;                                       /* 0x6F238 */
u8 g_sound_countdown_screen_se_played;                      /* 0x6F239 */
u32 g_sound_race_flags;                                     /* 0x6F23C */
static s8 s_sound_boost_count;                              /* 0x6F240: players counted in a pit area (CAR_FLAG3_PIT) */
static s8 s_sound_brake_count;                              /* 0x6F241: players braking hard in the last frame */
static u8 s_sound_final_lap_prepared;                       /* 0x6F242 */
u8 g_sound_pilot_seq_started;                               /* 0x6F243 */
u8 g_sound_race_se_on;                                      /* 0x6F244 */
static u8 s_sound_unk_6F245;                          /* 0x6F245: never set (sound_open: driver part 0x10 level) */
static u8 s_sound_part_fade_step[4];                  /* 0x6F248: level step per frame of the driver parts' fade */
static s8 s_sound_car_hit_counts[SOUND_CAR_NUM][2];    /* 0x6F24C: [0] hits in a row, [1] frames since */
static s8 s_sound_car_scrape_counts[SOUND_CAR_NUM][2]; /* 0x6F288: same for sound_car_scrape */
s8 g_sound_player_count;                              /* 0x6F2C4 */
u32 g_sound_player_flags[SOUND_PLAYER_NUM];           /* 0x6F2C8 */
static u8 s_sound_car_goal_state[SOUND_CAR_NUM][2];   /* 0x6F2D8: [0] state of sound_car_goal_state */
u8 g_sound_unk_6F314;                                 /* 0x6F314 */
u8 g_sound_unk_6F315;                                 /* 0x6F315 */
u8 g_sound_goal_bgm_pending;                          /* 0x6F316 */
u8 g_sound_retire_bgm_pending;                        /* 0x6F317 */
s16 g_sound_delayed_se_frames;                        /* 0x6F318 */
u8 g_sound_bgm_locked;                                /* 0x6F31A */
static s16 s_sound_bgm_volume[SOUND_STREAM_NUM];      /* 0x6F31C: volume a fade-in ends at */
static f32 s_sound_bgm_fade_volume[SOUND_STREAM_NUM]; /* 0x6F320: volume during a fade */
static u8 s_sound_bgm_random;                         /* 0x6F328: index into s_sound_random_bgm */
/* 0x6F32C: Car.strafe_roll of the player's machine while effect 0xA9091B00 plays, else 0
 * (sound_car_state_se; indexed by player, sized like the per-machine tables) */
static s16 s_sound_player_strafe_roll[SOUND_CAR_NUM];
/* 0x6F368: like s_sound_car_hit_counts, for CAR_FLAG_LANDED (sound_race_landing_update): [0] frames with
 * the flag in a row (0..6), [1] frames since (up to 60) */
static s8 s_sound_car_landing_counts[SOUND_CAR_NUM][2];
f32 g_sound_car_level[SOUND_CAR_NUM]; /* 0x6F3A4 */
/* 0x6F41C: the slider value (0..100) of each player's machine settings, last told to sound_slider_update.
 * The console object is 0x104 bytes (to 0x6F51F); the callers use entries 0..3. */
#define SOUND_SLIDER_NUM 0x104
static u8 s_sound_slider[SOUND_SLIDER_NUM];

/* g_sound_course_bgm_alt (g_sound_course_bgm_alt) */
u8 g_sound_course_bgm_alt;

/* port: "no machine" in SoundPlayer.car (sound_open, sound_race_reset, camera_sound_update_cars). The race updates
 * sound_race_update, sound_race_landing_update and sound_race_input_update loop over g_sound_player_count slots, also
 * over slots that hold it (the first frames after sound_race_reset; an extra slot whose machine went silent). */
#define SOUND_NO_CAR 0xFF
/* port: the original's addresses (main_rel .bss) of the per-machine counter tables and of s_sound_slider. */
#define SOUND_HIT_COUNTS_ORIG 0x6F24C
#define SOUND_SCRAPE_COUNTS_ORIG 0x6F288
#define SOUND_LANDING_COUNTS_ORIG 0x6F368
#define SOUND_SLIDER_ORIG 0x6F41C
static s8 s_sound_counter_sink[2];

/* port: byte `k` of machine `car`'s entry of a s8[SOUND_CAR_NUM][2] counter table at the original's address `orig`.
 * The original indexes the tables with SOUND_NO_CAR too: entry 255 is 0x1FE bytes past a table's start, on another
 * object of the .bss, and this gives that object's byte, as the console reads and writes it: the hit and scrape
 * counters -> s_sound_slider[0x2E..0x2F] and [0x6A..0x6B] (only entries 0..3 are read elsewhere), the landing
 * counters -> bytes 2 and 3 of the 17th float of camera.c's s_camera_car_dist (written for every machine before each
 * read there). */
static s8* sound_car_counter(s8 (*table)[2], u32 orig, u8 car, s32 k) {
    u8* other;

    if (car < SOUND_CAR_NUM) {
        return &table[car][k];
    }
    orig += (u32)car * 2 + (u32)k;
    if (orig >= SOUND_SLIDER_ORIG && orig < SOUND_SLIDER_ORIG + SOUND_SLIDER_NUM) {
        return (s8*)&s_sound_slider[orig - SOUND_SLIDER_ORIG];
    }
    other = camera_car_dist_orig_byte(orig);
    return other != NULL ? (s8*)other : &s_sound_counter_sink[k];
}

/* port: car_get_flags / car_get_speed of a slot's machine. For SOUND_NO_CAR the original reads machine 255 of the
 * car array (car_get_flags 0x864E8, car_get_speed 0x8652C: 0x61BE0 bytes past its start), whatever the main heap
 * holds there; the port reads no memory and gives 0. */
static u32 sound_car_flags(u8 car) { return car == SOUND_NO_CAR ? 0 : car_get_flags(car); }
/* Caller: sound_race_landing_update. */
static f32 sound_car_speed(u8 car) { return car == SOUND_NO_CAR ? 0.0f : car_get_speed(car); }

/* ---- functions -------------------------------------------------------------------------------- */

/* Waits until the AX frame callback ran once (sound_ax_frame clears s_sound_frame_pending). When it
 * did not run within 100 ms the audio libraries are restarted (sound_restart). The game has it
 * inlined everywhere. */
static void sound_wait_ax_frame(void) {
    s_sound_wait_tick = OSGetTick();
    s_sound_frame_pending = 1;
    while (s_sound_frame_pending != 0) {
        if ((OSTick)(OSGetTick() - s_sound_wait_tick) >= OSMillisecondsToTicks(100)) {
            s_sound_frame_pending = 0;
            s_sound_restarting = 1;
            sound_restart();
        }
        /* port: safe point - the AX frame callback runs on the audio side */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
}

/* AXFX allocation hook (AXFXSetHooks): allocates from the resident heap. */
/* @orig main_rel 0x0009FE74 */
void* sound_fx_alloc(u32 size) {
    void* ptr;

    s_sound_fx_saved_heap = heap_set_current(alloc_get_resident_heap());
    ptr = alloc_malloc(g_main_heap, size, "sound.c", 0x94);
    heap_set_current(s_sound_fx_saved_heap);
    return ptr;
}

/* AXFX free hook. */
/* @orig main_rel 0x0009FEE8 */
void sound_fx_free(void* ptr) {
    s_sound_fx_saved_heap = heap_set_current(alloc_get_resident_heap());
    alloc_free(g_main_heap, ptr, "sound.c", 0x9C);
    heap_set_current(s_sound_fx_saved_heap);
}

/* ADX error callback (ADXT_EntryErrFunc): ignores the error. */
/* @orig main_rel 0x0009FF50 */
void sound_adx_error(void* obj, char* msg) {
    (void)obj;
    (void)msg;
}

/* sasnd error callback (sasnd_set_error_callback): ignores the error. */
/* @orig main_rel 0x0009FF54 */
void sound_sasnd_error(s32 error, u32 info) {
    (void)error;
    (void)info;
}

/* AX frame callback (AXRegisterCallback, every 5 ms): runs the driver, the articulators and the
 * mixer, and tells sound_wait_ax_frame that a frame passed. */
/* @orig main_rel 0x0009FF58 */
void sound_ax_frame(void) {
    if (s_sound_driver_running) {
        sasnd_update();
        AXARTServiceSounds();
        MIXUpdateSettings();
    }
    s_sound_frame_pending = 0;
}

/* Sets up ARAM and its DMA queue (called by the start-up before sound_init). */
/* @orig main_rel 0x0009FF9C */
void sound_aram_init(void) {
    ARInit(s_sound_aram_stack, 2);
    ARQInit();
    s_sound_initialized = 0;
}

/* Starts the audio libraries, the sound driver, the ADX middleware and the two music players. */
/* @orig main_rel 0x0009FFD8 */
void sound_init(void) {
    AIInit(NULL);
    s_sound_restarting = 0;
    s_sound_driver_running = 0;
    AXFXSetHooks(sound_fx_alloc, sound_fx_free);
    AXInit();
    AXARTInit();
    MIXInit();
    AXRegisterCallback(sound_ax_frame);
    ADXGC_SetupFileSystem(NULL);
    ADXM_SetupThrd(NULL);
    ADXT_Init();
    ADXT_EntryErrFunc(sound_adx_error, NULL);
    g_sound_bgm_flags = 0;
    g_sound_unk_6EAB8 = 0;
    s_sound_bgm_fade_step[0] = 26.666666f; /* 400 / 15 */
    s_sound_bgm_fade_step[1] = 26.666666f;
    s_sound_bgm_id = SOUND_BGM_NONE;
    g_sound_unk_6EAC5 = 0;
    g_sound_race_active = 0;

    alloc_use_resident_heap();
    s_sound_main_area = alloc_malloc(g_main_heap, 0x28000, "sound.c", 0xF4);
    s_sound_aram_area = ARAlloc(0x6BE000);
    mem_set_fast(s_sound_main_area, 0, 0x28000);
    sasnd_init(1, 0x28000, 0x6BE000, s_sound_main_area, s_sound_aram_area);
    sasnd_set_command_callback(sound_sasnd_command);
    sasnd_set_error_callback(sound_sasnd_error);
    sasnd_set_fx_heap(alloc_get_resident_heap());

    g_sound_streams = alloc_malloc(g_main_heap, sizeof(SoundStreams), "sound.c", 0x10B);
    mem_set_fast(g_sound_streams, 0, sizeof(SoundStreams));
    g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE);
    g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE);
    g_sound_streams->unk_08 = 0;
    g_sound_streams->unk_0C = 0;
    if (OSGetSoundMode() == OS_SOUND_MODE_MONO) {
        sound_driver_command(0, 0xA0000900, 0);
        ADXT_SetOutputMono(1);
    } else {
        sound_driver_command(0, 0xA0000800, 0);
    }
    AXUnknownClearFlags();
    AXInitProfile(s_sound_ax_profiles, SOUND_AX_PROFILE_NUM);
    g_sound_unk_6EA98 = 0;
    s_sound_initialized = 1;
}

/* Once per frame: the fades, the race effect mute, the ADX server and the AX voice count. */
/* @orig main_rel 0x000A0214 */
void sound_update(void) {
    u32 count;
    u32 i;

    if (s_sound_restarting != 0) {
        return;
    }
    sound_fade_update();
    s_sound_se_mute = game_race_ended() != 0;
    if (g_sound_streams != NULL) {
        ADXM_ExecMain();
        count = AXGetProfile();
        for (i = 0; i < count; i++) {
            s_sound_ax_voices = s_sound_ax_profiles[i].axNumVoices;
        }
    }
}

/* Stops everything sound_init started (the console reset). */
/* @orig main_rel 0x000A02F0 */
void sound_quit(void) {
    if (s_sound_initialized == 0) {
        return;
    }
    sound_wait_ax_frame();
    sasnd_bank_unload(0);
    alloc_use_resident_heap();
    alloc_free(g_main_heap, s_sound_main_area, "sound.c", 0x1BF);
    alloc_restore_heap();
    sasnd_quit();
    ARFree(&s_sound_aram_area);
    if (g_sound_streams == NULL) {
        return;
    }
    alloc_use_resident_heap();
    if (g_sound_streams->adxt[0] != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[0], -999);
        ADXT_Stop(g_sound_streams->adxt[0]);
        if (reset_is_requested() == 0) {
            ADXT_Destroy(g_sound_streams->adxt[0]);
        }
    }
    if (g_sound_streams->adxt[1] != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[1], -999);
        ADXT_Stop(g_sound_streams->adxt[1]);
        if (reset_is_requested() == 0) {
            ADXT_Destroy(g_sound_streams->adxt[1]);
        }
    }
    g_sound_streams->adxt[0] = NULL;
    g_sound_streams->adxt[1] = NULL;
    ADXT_Finish();
    ADXM_ShutdownThrd();
    alloc_free(g_main_heap, g_sound_streams, "sound.c", 0x1DA);
    g_sound_streams = NULL;
    alloc_restore_heap();
    AXARTQuit();
    MIXQuit();
    AXQuit();
}

/* Driver command 0x24 callback (sasnd_set_command_callback): a marker in a sequence. */
/* @orig main_rel 0x000A04AC */
void sound_sasnd_command(s32 part, s32 value) {
    (void)part;
    (void)value;
    s_sound_seq_marker = 1;
    s_sound_seq_marker_latched = 1;
}

/* Recovery when AX stopped calling back (sound_wait_ax_frame): registers the callbacks again,
 * clears the driver's main memory and recreates the music players. */
/* @orig main_rel 0x000A04C4 */
void sound_restart(void) {
    s_sound_driver_running = 0;
    AXFXSetHooks(sound_fx_alloc, sound_fx_free);
    AXRegisterCallback(sound_ax_frame);
    ADXGC_SetupFileSystem(NULL);
    ADXM_SetupThrd(NULL);
    ADXT_EntryErrFunc(sound_adx_error, NULL);
    g_sound_bgm_flags = 0;
    g_sound_unk_6EAB8 = 0;
    s_sound_bgm_fade_step[0] = 26.666666f;
    s_sound_bgm_fade_step[1] = 26.666666f;
    s_sound_bgm_id = SOUND_BGM_NONE;
    g_sound_unk_6EAC5 = 0;
    mem_set_fast(s_sound_main_area, 0, 0x28000);
    sasnd_set_command_callback(sound_sasnd_command);
    sasnd_set_error_callback(sound_sasnd_error);
    sasnd_set_fx_heap(alloc_get_resident_heap());

    ADXT_Stop(g_sound_streams->adxt[0]);
    ADXT_Destroy(g_sound_streams->adxt[0]);
    ADXT_Stop(g_sound_streams->adxt[1]);
    ADXT_Destroy(g_sound_streams->adxt[1]);
    mem_set_fast(g_sound_streams, 0, sizeof(SoundStreams));
    g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE);
    g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE);
    g_sound_streams->unk_08 = 0;
    g_sound_streams->unk_0C = 0;
    if (OSGetSoundMode() == OS_SOUND_MODE_MONO) {
        sound_driver_command(0, 0xA0000900, 0);
        ADXT_SetOutputMono(1);
    } else {
        sound_driver_command(0, 0xA0000800, 0);
    }
    s_sound_initialized = 1;
    s_sound_restarting = 0;
}

/* Start of a mode: loads its SE pack, recreates missing music players and resets the race sound
 * state and the driver parts. */
/* @orig main_rel 0x000A0680 */
void sound_open(void) {
    s32 i;

    if (s_sound_restarting != 0) {
        return;
    }
    sound_wait_ax_frame();
    sound_se_pack_load();
    sound_wait_ax_frame();
    if (g_sound_streams != NULL) {
        if (g_sound_streams->adxt[0] == NULL) {
            g_sound_streams->adxt[0] = ADXT_Create(2, g_sound_streams->work[0], SOUND_ADXT_WORK_SIZE);
        }
        if (g_sound_streams->adxt[1] == NULL) {
            g_sound_streams->adxt[1] = ADXT_Create(2, g_sound_streams->work[1], SOUND_ADXT_WORK_SIZE);
        }
    }
    g_sound_race_active = 1;
    s_sound_driver_running = 1;
    mem_set_fast(g_sound_players, 0, sizeof(g_sound_players));
    for (i = 0; i < SOUND_PLAYER_NUM; i++) {
        g_sound_players[i].car = 0xFF;
        g_sound_players[i].volume = 0;
        s_sound_player_scrape_count[i] = 0;
    }
    mem_set_fast(s_sound_ax_profiles, 0, sizeof(s_sound_ax_profiles));
    g_sound_bgm_flags = 0;
    g_sound_countdown = 0;
    g_sound_countdown_screen_se_played = 0;
    g_sound_race_flags = 0;
    s_sound_bgm_id = SOUND_BGM_NONE;
    s_sound_boost_count = 0;
    s_sound_brake_count = 0;
    s_sound_final_lap_prepared = 0;
    g_sound_pilot_seq_started = 0;
    g_sound_race_se_on = 1;
    if (s_sound_unk_6F245 != 0) {
        sound_driver_command(0x10, 0xA0010000, 0);
    } else {
        sound_driver_command(0x10, 0xA0010000, 0x7F);
    }
    sound_driver_command(0x10, 0xA0100000, 0x7F);
    sound_se_send(0x10, 0xA5100000, 0);
    sound_se_send(0, 0xA6000000, 0);
    sound_se_send(1, 0xA6000000, 0);
    sound_se_send(2, 0xA6000000, 0);
    sound_se_send(3, 0xA6000000, 0);
    sound_se_send(6, 0xA6000000, 0);
    sound_se_send(7, 0xA6000000, 0);
    sound_se_send(5, 0xA6000000, 0);
    sound_se_send(4, 0xA6000000, 0);
    s_sound_part_fade_step[0] = 9;
    s_sound_part_fade_step[1] = 9;
    s_sound_part_fade_step[2] = 9;
    s_sound_part_fade_step[3] = 9;
}

/* Once per race frame (game.c): the machine noises, the pit area / brake effects, the per-machine
 * effect counters and the final-lap music switch. */
/* @orig main_rel 0x000A0978 */
void sound_race_update(void) {
    s32 i;
    u8 car;
    u32 car_flags;
    s8* hits;
    s8* since;

    if (game_is_own_scene_or_replay() == 0 || s_sound_restarting != 0) {
        return;
    }
    sound_race_landing_update();
    sound_race_input_update();
    for (i = 0; i < g_sound_player_count; i++) {
        car = g_sound_players[i].car;
        car_flags = sound_car_flags(car); /* port: SOUND_NO_CAR (the call at 0xA09D4) */
        /* port: the counters through sound_car_counter, for SOUND_NO_CAR's entries (0xA09E0..0xA0A5C) */
        if (!(car_flags & CAR_FLAG_WALL_HIT)) {
            hits = sound_car_counter(s_sound_car_hit_counts, SOUND_HIT_COUNTS_ORIG, car, 0);
            since = sound_car_counter(s_sound_car_hit_counts, SOUND_HIT_COUNTS_ORIG, car, 1);
            (*since)++;
            if (*since > 10) {
                *hits = 0;
                *since = 10;
            }
        }
        if (!(car_flags & CAR_FLAG_CAR_HIT)) {
            hits = sound_car_counter(s_sound_car_scrape_counts, SOUND_SCRAPE_COUNTS_ORIG, car, 0);
            since = sound_car_counter(s_sound_car_scrape_counts, SOUND_SCRAPE_COUNTS_ORIG, car, 1);
            (*since)++;
            if (*since > 30) {
                *hits = 0;
                *since = 30;
            }
        }
    }
    sound_race_delayed_se_update();
    sound_race_update_empty();
    sound_bgm_final_lap_update();
}

/* End of a mode: silences and unloads its SE pack, then destroys the music players unless the
 * music goes on (reset pending, or MD_SEL / SMD_SEL_MACHINE). */
/* @orig main_rel 0x000A0AA4 */
void sound_close(void) {
    if (s_sound_restarting != 0) {
        return;
    }
    if (g_sound_race_active) {
        sound_se_send(0x10, 0xA6000000, 0);
        sound_se_send(0x10, 0xA5100000, 0);
        sound_driver_command(0x10, 0xA0000300, 0);
        sound_driver_command(0x10, 0xA0000400, 0);
        sound_driver_command(0x10, 0xA0000100, 0);
        sound_wait_ax_frame();
        sound_se_pack_unload();
        g_sound_race_active = 0;
    }
    if (g_sound_streams == NULL || reset_is_requested() != 0) {
        return;
    }
    if (g_game_mode == MD_SEL && g_game_submode == SMD_SEL_MACHINE) {
        return;
    }
    if (g_sound_streams->adxt[0] != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[0], -999);
        ADXT_Stop(g_sound_streams->adxt[0]);
        ADXT_Destroy(g_sound_streams->adxt[0]);
    }
    if (g_sound_streams->adxt[1] != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[1], -999);
        ADXT_Stop(g_sound_streams->adxt[1]);
        ADXT_Destroy(g_sound_streams->adxt[1]);
    }
    g_sound_streams->adxt[0] = NULL;
    g_sound_streams->adxt[1] = NULL;
}

/* Silences the race effects (game.c: when the race is paused, at the course intro and at the race result); nothing
 * while g_sound_race_active is 0. */
/* @orig main_rel 0x000A0C68 */
void sound_race_se_stop(void) {
    s32 part;

    if (!g_sound_race_active) {
        return;
    }
    sound_se_send(0x10, 0xA6000000, 0);
    sound_se_send(0x10, 0xA5100000, 0);
    for (part = 1; part < 4; part++) {
        sound_driver_command(part, 0xA0000300, 0);
    }
    sound_driver_command(0x10, 0xA0000400, 0);
    mem_set_fast(g_sound_players, 0, sizeof(g_sound_players));
    g_sound_race_se_on = 0;
}

/* Lets the race effects play again. */
/* @orig main_rel 0x000A0D20 */
void sound_race_se_resume(void) {
    if (!g_sound_race_active) {
        return;
    }
    g_sound_race_se_on = 1;
    s_sound_boost_count = 0;
    g_sound_player_flags[0] &= ~CAR_FLAG_NO_INPUT;
    g_sound_player_flags[1] &= ~CAR_FLAG_NO_INPUT;
    g_sound_player_flags[2] &= ~CAR_FLAG_NO_INPUT;
    g_sound_player_flags[3] &= ~CAR_FLAG_NO_INPUT;
}

/* Reads a SE pack and hands it to the driver bank `slot` (inlined by the game; allocation lines 0x2FE
 * and 0x317). */
static void sound_se_pack_read(const char* path, u32 slot) {
    DVDFileInfo file;
    u32 size;
    u8* buf;

    DVDOpen(path, &file);
    size = (file.length + 0x1F) & ~0x1Fu;
    buf = alloc_malloc(g_main_heap, size, "sound.c", 0x2FE);
    if (buf != NULL) {
        dvderr_read(&file, buf, (s32)size, 0);
        DVDClose(&file);
        sasnd_bank_load(buf, slot);
        alloc_free(g_main_heap, buf, "sound.c", 0x317);
    }
}

/* Loads the SE pack of the current mode. */
/* @orig main_rel 0x000A0D7C */
void sound_se_pack_load(void) {
    switch (g_game_mode) {
        case MD_ACSETUP:
        case MD_TITLE:
            sound_se_pack_read(s_sound_se_packs[0], 0);
            sasnd_fx_request((s32)0xA4000000, 0);
            break;
        case MD_GAME:
        case MD_MOVIE:
        case MD_STORY:
        case MD_REPLAY:
            sound_se_pack_read(s_sound_se_packs[1], 1);
            break;
        case MD_SEL:
        case MD_CUSTOMIZE:
        case MD_PILOTPOINT:
            sound_se_pack_read(s_sound_se_packs[2], 2);
            break;
        case MD_TEST:
            if (g_game_submode != SMD_TEST_SOUND) {
                sound_se_pack_read(s_sound_se_packs[3], 3);
            }
            break;
        case MD_WINNING:
        case MD_INTERVIEW:
            sound_se_pack_read(s_sound_se_packs[3], 3);
            break;
    }
}

/* Unloads the SE pack of the current mode (PACK0 stays loaded). */
/* @orig main_rel 0x000A116C */
void sound_se_pack_unload(void) {
    switch (g_game_mode) {
        case MD_GAME:
        case MD_MOVIE:
        case MD_STORY:
        case MD_REPLAY:
            sasnd_bank_unload(1);
            break;
        case MD_SEL:
        case MD_CUSTOMIZE:
        case MD_PILOTPOINT:
            sasnd_bank_unload(2);
            break;
        case MD_TEST:
            if (g_game_submode != SMD_TEST_SOUND) {
                sasnd_bank_unload(3);
            }
            break;
        case MD_WINNING:
        case MD_INTERVIEW:
            sasnd_bank_unload(3);
            break;
    }
}

/* Start of a race (game.c): resets the per-race sound state. */
/* @orig main_rel 0x000A11EC */
void sound_race_reset(void) {
    s32 i;

    if (s_sound_restarting != 0) {
        return;
    }
    for (i = 0; i < SOUND_PLAYER_NUM; i++) {
        g_sound_players[i].volume = 0;
    }
    mem_set_fast(s_sound_car_goal_state, 0, sizeof(s_sound_car_goal_state));
    mem_set_fast(g_sound_players, 0, sizeof(g_sound_players));
    for (i = 0; i < SOUND_PLAYER_NUM; i++) {
        g_sound_players[i].volume = 0;
        g_sound_players[i].car = 0xFF;
    }
    g_sound_bgm_flags = 0;
    g_sound_unk_6F314 = 0;
    g_sound_unk_6F315 = 0;
    g_sound_goal_bgm_pending = 1;
    g_sound_retire_bgm_pending = 1;
    g_sound_countdown_screen_se_played = 0;
    g_sound_race_flags = 0;
    g_sound_delayed_se_frames = 0;
    s_sound_boost_count = 0;
    s_sound_brake_count = 0;
    s_sound_final_lap_prepared = 0;
    g_sound_pilot_seq_started = 0;
    g_sound_race_se_on = 1;
    sound_driver_command(0x10, 0xA0000300, 0);
    sound_se_send(6, 0xA6000000, 0);
    sound_se_send(7, 0xA6000000, 0);
    sound_se_send(5, 0xA6000000, 0);
    sound_se_send(4, 0xA6000000, 0);
    sound_driver_command(0x10, 0xA0100000, 0x7F);
    s_sound_part_fade_step[0] = 9;
    s_sound_part_fade_step[1] = 9;
    s_sound_part_fade_step[2] = 9;
    s_sound_part_fade_step[3] = 9;
}

/* sound_open for the title logos and the arcade set-up mode (MD_ACSETUP). */
/* @orig main_rel 0x000A1340 */
void sound_title_open(void) { sound_open(); }

/* Update of the sound of the title logos and of the arcade set-up mode (MD_ACSETUP): nothing. Callers:
 * acsetup_update, title_logo_update. */
/* @orig main_rel 0x000A1360 */
void sound_title_update(void) {}

/* sound_close for the title logos and the arcade set-up mode (MD_ACSETUP) (the same code, with the SE pack
 * unload inlined). */
/* @orig main_rel 0x000A1364 */
void sound_title_close(void) {
    if (s_sound_restarting != 0) {
        return;
    }
    if (g_sound_race_active) {
        sound_se_send(0x10, 0xA6000000, 0);
        sound_se_send(0x10, 0xA5100000, 0);
        sound_driver_command(0x10, 0xA0000300, 0);
        sound_driver_command(0x10, 0xA0000400, 0);
        sound_driver_command(0x10, 0xA0000100, 0);
        sound_wait_ax_frame();
        sound_se_pack_unload();
        g_sound_race_active = 0;
    }
    if (g_sound_streams == NULL || reset_is_requested() != 0) {
        return;
    }
    if (g_game_mode == MD_SEL && g_game_submode == SMD_SEL_MACHINE) {
        return;
    }
    if (g_sound_streams->adxt[0] != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[0], -999);
        ADXT_Stop(g_sound_streams->adxt[0]);
        ADXT_Destroy(g_sound_streams->adxt[0]);
    }
    if (g_sound_streams->adxt[1] != NULL) {
        ADXT_SetOutVol(g_sound_streams->adxt[1], -999);
        ADXT_Stop(g_sound_streams->adxt[1]);
        ADXT_Destroy(g_sound_streams->adxt[1]);
    }
    g_sound_streams->adxt[0] = NULL;
    g_sound_streams->adxt[1] = NULL;
}

/* Starts music `bgm` on player `adxt` (one of g_sound_streams->adxt). A pending fade-in of that
 * player keeps fading, now up to the music's volume; otherwise the music starts at its volume.
 * While a fade-in runs on either player the music starts at -40 dB. */
/* @orig main_rel 0x000A1588 */
void sound_bgm_play(ADXT adxt, u8 bgm) {
    u32 flags;

    if (g_sound_bgm_locked != 0 || adxt == NULL || adxt == SOUND_ADXT_INVALID) {
        return;
    }
    if (adxt == g_sound_streams->adxt[0]) {
        flags = g_sound_bgm_flags;
        g_sound_bgm_flags = flags & ~SOUND_BGM_FADE_OUT_0;
        if (flags & SOUND_BGM_FADE_IN_0) {
            s_sound_bgm_volume[0] = s_sound_bgm_volumes[bgm];
        } else {
            s_sound_bgm_fade_step[0] = 26.666666f; /* 400 / 15 */
            s_sound_bgm_fade_volume[0] = (f32)s_sound_bgm_volumes[bgm];
        }
    }
    if (adxt == g_sound_streams->adxt[1]) {
        flags = g_sound_bgm_flags;
        g_sound_bgm_flags = flags & ~SOUND_BGM_FADE_OUT_1;
        if (flags & SOUND_BGM_FADE_IN_1) {
            s_sound_bgm_volume[1] = s_sound_bgm_volumes[bgm];
        } else {
            s_sound_bgm_fade_step[1] = 16.666666f; /* 400 / 24 */
            s_sound_bgm_fade_volume[1] = (f32)s_sound_bgm_volumes[bgm];
        }
    }
    ADXT_StartFname(adxt, s_sound_bgm_files[bgm]);
    flags = g_sound_bgm_flags;
    if (flags & (SOUND_BGM_FADE_IN_0 | SOUND_BGM_FADE_IN_1)) {
        if (flags & SOUND_BGM_FADE_IN_0) {
            s_sound_bgm_fade_volume[0] = -400.0f;
        }
        if (flags & SOUND_BGM_FADE_IN_1) {
            s_sound_bgm_fade_volume[1] = -400.0f;
        }
        ADXT_SetOutVol(adxt, SOUND_BGM_FADE_FLOOR);
    } else {
        ADXT_SetOutVol(adxt, s_sound_bgm_volumes[bgm]);
    }
    s_sound_bgm_id = bgm;
}

/* sound_bgm_play unless `bgm` is the music started last (player 1 resets its fade step to 10). */
/* @orig main_rel 0x000A176C */
void sound_bgm_change(ADXT adxt, u8 bgm) {
    u32 flags;

    if (g_sound_bgm_locked != 0 || s_sound_bgm_id == bgm || adxt == NULL || adxt == SOUND_ADXT_INVALID) {
        return;
    }
    if (adxt == g_sound_streams->adxt[0]) {
        flags = g_sound_bgm_flags;
        g_sound_bgm_flags = flags & ~SOUND_BGM_FADE_OUT_0;
        if (flags & SOUND_BGM_FADE_IN_0) {
            s_sound_bgm_volume[0] = s_sound_bgm_volumes[bgm];
        } else {
            s_sound_bgm_fade_step[0] = 26.666666f; /* 400 / 15 */
            s_sound_bgm_fade_volume[0] = (f32)s_sound_bgm_volumes[bgm];
        }
    }
    if (adxt == g_sound_streams->adxt[1]) {
        flags = g_sound_bgm_flags;
        g_sound_bgm_flags = flags & ~SOUND_BGM_FADE_OUT_1;
        if (flags & SOUND_BGM_FADE_IN_1) {
            s_sound_bgm_volume[1] = s_sound_bgm_volumes[bgm];
        } else {
            s_sound_bgm_fade_step[1] = 10.0f; /* 400 / 40 */
            s_sound_bgm_fade_volume[1] = (f32)s_sound_bgm_volumes[bgm];
        }
    }
    ADXT_StartFname(adxt, s_sound_bgm_files[bgm]);
    flags = g_sound_bgm_flags;
    if (flags & (SOUND_BGM_FADE_IN_0 | SOUND_BGM_FADE_IN_1)) {
        if (flags & SOUND_BGM_FADE_IN_0) {
            s_sound_bgm_fade_volume[0] = -400.0f;
        }
        if (flags & SOUND_BGM_FADE_IN_1) {
            s_sound_bgm_fade_volume[1] = -400.0f;
        }
        ADXT_SetOutVol(adxt, SOUND_BGM_FADE_FLOOR);
    } else {
        ADXT_SetOutVol(adxt, s_sound_bgm_volumes[bgm]);
    }
    s_sound_bgm_id = bgm;
}

/* Plays the theme of the pilot of `machine` (Captain Falcon's for the extra models). */
/* @orig main_rel 0x000A1964 */
void sound_bgm_play_pilot(u8 machine) {
    SoundStreams* streams = g_sound_streams;
    s8 bgm;

    if (streams == NULL) {
        return;
    }
    bgm = machine < 41 ? s_sound_pilot_bgm[machine] : -1;
    if (bgm == -1) {
        sound_bgm_play(streams->adxt[0], SOUND_BGM_CAPTAIN_FALCON);
    } else {
        sound_bgm_play(streams->adxt[0], (u8)bgm);
    }
}

/* Starts the driver sequence of the pilot of `machine` (0x29..0x2C: the extra models) while the
 * music plays; once until live_camera.c clears g_sound_pilot_seq_started. */
/* @orig main_rel 0x000A1CE8 */
void sound_pilot_seq_start(u8 machine) {
    SoundStreams* streams = g_sound_streams;
    s16 seq;

    if (streams == NULL || machine >= 0x2D || g_sound_pilot_seq_started != 0) {
        return;
    }
    if (ADXT_GetStat(streams->adxt[0]) != ADXT_STAT_PLAYING) {
        return;
    }
    if (machine < 41) {
        seq = s_sound_pilot_seq[machine];
    } else if (machine == 0x29) {
        seq = 0x100;
    } else if (machine == 0x2A) {
        seq = 0;
    } else if (machine == 0x2B) {
        seq = 0x200;
    } else /* machine == 0x2C */ {
        seq = 0x300;
    }
    sasnd_queue_put((u32)(s32)seq | 0xA8000000);
    g_sound_pilot_seq_started = 1;
}

/* Plays the music of `course` (the unlocked alternatives when selected; courses without their own
 * music cycle through s_sound_random_bgm). Not in the title module's attract mode or a replay. */
/* @orig main_rel 0x000A1DCC */
void sound_bgm_play_course(u8 course) {
    s8 bgm;

    if (g_game_mode == MD_TITLE || g_sound_streams == NULL || replay_is_playing() != 0) {
        return;
    }
    s_sound_bgm_id = SOUND_BGM_NONE;
    if (course > 0x2D) {
        bgm = -1;
    } else if (g_sound_course_bgm_alt != 0 || g_sel_bgm_alt_a != 0) {
        bgm = SOUND_BGM_SECRET_MC;
    } else if (g_sel_bgm_alt_b != 0) {
        bgm = SOUND_BGM_SECRET_BB;
    } else {
        bgm = s_sound_course_bgm[course];
    }
    if (bgm == -1) {
        s_sound_bgm_random++;
        if (s_sound_bgm_random > 5) {
            s_sound_bgm_random = 0;
        }
        sound_bgm_play(g_sound_streams->adxt[0], s_sound_random_bgm[s_sound_bgm_random]);
    } else {
        sound_bgm_play(g_sound_streams->adxt[0], (u8)bgm);
    }
}

/* Final lap of `course` (game.c): starts its final-lap music paused on player 1 and the sequence
 * whose marker switches to it (sound_bgm_final_lap_update). Once per race. */
/* @orig main_rel 0x000A2210 */
void sound_bgm_prepare_final_lap(u8 course) {
    s16 seq;
    s8 bgm;

    if (g_sound_streams == NULL || g_sound_course_bgm_alt != 0 || g_sel_bgm_alt_a != 0 || g_sel_bgm_alt_b != 0 ||
        s_sound_final_lap_prepared != 0) {
        return;
    }
    if (replay_is_playing() != 0 || ADXT_GetStat(g_sound_streams->adxt[0]) != ADXT_STAT_PLAYING) {
        return;
    }
    if (course > 0x2D) {
        bgm = -1;
        seq = -1;
    } else {
        bgm = s_sound_final_lap[course].bgm;
        seq = s_sound_final_lap[course].seq;
    }
    if (bgm != -1) {
        sound_bgm_play(g_sound_streams->adxt[1], (u8)bgm);
        ADXT_Pause(g_sound_streams->adxt[1], 1);
        sasnd_queue_put((u32)(s32)seq | 0xA8000000);
    }
    s_sound_final_lap_prepared = 1;
    g_sound_race_flags |= 0x20;
}

/* Every race frame: when the leader is on the final lap and the sequence marker arrived, stops
 * the course music and lets the final-lap music (paused on player 1) play. */
/* @orig main_rel 0x000A24CC */
void sound_bgm_final_lap_update(void) {
    GameSettings settings;
    CarCourse* racer;
    u8 course;
    u8 car;
    s8 bgm;
    u32 i;

    if (g_game_mode != MD_GAME && g_game_mode != MD_STORY) {
        return;
    }
    if (game_get_race_state() != 0x29) {
        return;
    }
    game_get_settings(&settings);
    if (g_sound_course_bgm_alt != 0 || g_sel_bgm_alt_a != 0 || g_sel_bgm_alt_b != 0) {
        return;
    }
    if (settings.race_kind == 3 || settings.race_kind == 4 || settings.laps == 1) {
        return;
    }
    if (replay_is_playing() != 0) {
        return;
    }
    course = settings.course;
    for (i = 0; i < SOUND_CAR_NUM; i++) {
        car = settings.rank_order[i];
        racer = settings.rank_course[i];
        if (!(car_get_flags(car) & CAR_FLAG_NOT_PLAYER)) {
            break;
        }
    }
    bgm = course > 0x2D ? -1 : s_sound_final_lap[course].bgm;
    if (car == 0xFF) {
        return;
    }
    if (racer->laps_done == (u8)(settings.laps - 1) && s_sound_seq_marker != 0 && s_sound_seq_marker_latched != 0 &&
        bgm != -1) {
        ADXT_Stop(g_sound_streams->adxt[0]);
        ADXT_Pause(g_sound_streams->adxt[1], 0);
        s_sound_seq_marker_latched = 0;
        g_sound_race_flags &= ~0x20;
    }
    s_sound_seq_marker = 0;
}

/* Runs the music fades and the fade-out of the driver parts and the players' SE slots (SOUND_SE_FADE_OUT).
 * Callers: sound_update (in main_prolog's main loop, unless the sound restarts) and sel_frame. */
/* @orig main_rel 0x000A266C */
void sound_fade_update(void) {
    SoundStreams* streams = g_sound_streams;
    SoundPlayer* player;
    s32 vol;
    s32 part;
    s32 level;
    s8 volume;
    u8 silent_parts;
    u8 silent_slots;

    if (streams == NULL) {
        return;
    }
    /* the music fades of streams 0 and 1, each only while its stream exists and g_sound_bgm_locked is 0 */
    if ((g_sound_bgm_flags & SOUND_BGM_FADE_IN_0) && streams->adxt[0] != NULL && g_sound_bgm_locked == 0) {
        s_sound_bgm_fade_volume[0] = s_sound_bgm_fade_volume[0] + s_sound_bgm_fade_step[0];
        vol = (s32)s_sound_bgm_fade_volume[0];
        if (s_sound_bgm_volume[0] > vol) {
            ADXT_SetOutVol(streams->adxt[0], vol);
        } else {
            ADXT_SetOutVol(streams->adxt[0], s_sound_bgm_volume[0]);
            g_sound_bgm_flags &= ~SOUND_BGM_FADE_IN_0;
        }
    }
    if ((g_sound_bgm_flags & SOUND_BGM_FADE_IN_1) && g_sound_streams->adxt[1] != NULL && g_sound_bgm_locked == 0) {
        /* the game takes the volume reached from player 0's fade here */
        vol = (s32)s_sound_bgm_fade_volume[0];
        s_sound_bgm_fade_volume[1] = s_sound_bgm_fade_volume[1] + s_sound_bgm_fade_step[1];
        if (s_sound_bgm_volume[1] > vol) {
            ADXT_SetOutVol(g_sound_streams->adxt[1], vol);
        } else {
            ADXT_SetOutVol(g_sound_streams->adxt[1], s_sound_bgm_volume[1]);
            g_sound_bgm_flags &= ~SOUND_BGM_FADE_IN_1;
        }
    }
    /* a fade out stops its stream once the volume less the step is at or below SOUND_BGM_FADE_FLOOR */
    if ((g_sound_bgm_flags & SOUND_BGM_FADE_OUT_0) && g_sound_streams->adxt[0] != NULL && g_sound_bgm_locked == 0) {
        s_sound_bgm_fade_volume[0] = s_sound_bgm_fade_volume[0] - s_sound_bgm_fade_step[0];
        vol = (s32)s_sound_bgm_fade_volume[0];
        if (vol > SOUND_BGM_FADE_FLOOR) {
            ADXT_SetOutVol(g_sound_streams->adxt[0], vol);
        } else {
            ADXT_Stop(g_sound_streams->adxt[0]);
            g_sound_bgm_flags &= ~SOUND_BGM_FADE_OUT_0;
        }
    }
    if ((g_sound_bgm_flags & SOUND_BGM_FADE_OUT_1) && g_sound_streams->adxt[1] != NULL && g_sound_bgm_locked == 0) {
        s_sound_bgm_fade_volume[1] = s_sound_bgm_fade_volume[1] - s_sound_bgm_fade_step[1];
        vol = (s32)s_sound_bgm_fade_volume[1];
        if (vol > SOUND_BGM_FADE_FLOOR) {
            ADXT_SetOutVol(g_sound_streams->adxt[1], vol);
        } else {
            ADXT_Stop(g_sound_streams->adxt[1]);
            g_sound_bgm_flags &= ~SOUND_BGM_FADE_OUT_1;
        }
    }

    /* the SE fade-out: driver parts 1 .. 3 (with SOUND_SE_FADE_KEEP_0) or 0 .. 3 get their volume less their
     * fade step, at least 0 */
    if (!(g_sound_bgm_flags & SOUND_SE_FADE_OUT)) {
        return;
    }
    silent_slots = 0;
    silent_parts = 0;
    if (g_sound_bgm_flags & SOUND_SE_FADE_KEEP_0) {
        for (part = 1; part < 4; part++) {
            level = sasnd_get_part_volume(part, (s32)0xA0100000) - s_sound_part_fade_step[part];
            if (level < 0) {
                level = 0;
            }
            sound_driver_command(part, 0xA0100000, level);
        }
        silent_parts = 1;
        for (part = 1; part < 4; part++) {
            if (sasnd_get_part_volume(part, (s32)0xA0100000) == 0) {
                silent_parts++;
            }
        }
        g_sound_race_se_on = 0;
        silent_slots = 1;
    } else {
        for (part = 0; part < 4; part++) {
            level = sasnd_get_part_volume(part, (s32)0xA0100000) - s_sound_part_fade_step[part];
            if (level < 0) {
                level = 0;
            }
            sound_driver_command(part, 0xA0100000, level);
        }
        for (part = 0; part < 4; part++) {
            if (sasnd_get_part_volume(part, (s32)0xA0100000) == 0) {
                silent_parts++;
            }
        }
    }
    /* in a race each player's SE slot goes 2 lower; one below 2 is set to 0, stopped (0xA6000000) and counted */
    if (g_sound_race_active) {
        player = g_sound_players;
        for (part = 0; part < SOUND_PLAYER_NUM; part++, player++) {
            volume = (s8)player->volume - 2;
            if (volume < 0) {
                volume = 0;
                sound_se_send(part, 0xA6000000, 0);
                silent_slots++;
            }
            sound_se_send(part, 0xA5100000, volume);
            player->volume = volume;
        }
        if (silent_slots >= 4) {
            sound_driver_command(0x10, 0xA0000400, 0);
        }
    } else {
        silent_slots = 4;
    }
    /* once both counts reach 4: the SE fade-out ends (SOUND_SE_FADE_OUT cleared) and the race SE loops stop */
    if (silent_parts >= 4 && silent_slots >= 4) {
        sound_driver_command(0x10, 0xA0000300, 0);
        sound_driver_command(0x10, 0xA0000100, 0);
        sound_driver_command(0x10, 0xA0100000, 0x7F);
        g_sound_bgm_flags &= ~SOUND_SE_FADE_OUT;
        sound_race_se_stop_loops();
    }
}

/* Sets the speeds of the fades the caller requested in g_sound_bgm_flags, to end in `frames`
 * frames. `mask`: 1 / 2 fade-in of player 0 / 1 (from -40 dB), 4 / 8 fade-out of player 0 / 1
 * (from the current volume; 0x40: player 1 at least 1 per frame), and the driver part levels. */
/* @orig main_rel 0x000A2A70 */
void sound_fade_start(u32 mask, s32 frames) {
    s32 part;
    s32 step;
    s32 level;

    if (frames <= 0) {
        return;
    }
    if (mask & 1) {
        g_sound_bgm_flags &= ~SOUND_BGM_FADE_OUT_0;
        s_sound_bgm_fade_step[0] = 400.0f / (f32)frames;
    }
    if (mask & 2) {
        g_sound_bgm_flags &= ~SOUND_BGM_FADE_OUT_1;
        s_sound_bgm_fade_step[1] = 400.0f / (f32)frames;
    }
    if (mask & 4) {
        s_sound_bgm_fade_volume[0] = (f32)ADXT_GetOutVol(g_sound_streams->adxt[0]);
        s_sound_bgm_fade_step[0] = (400.0f + (f32)ADXT_GetOutVol(g_sound_streams->adxt[0])) / (f32)frames;
        g_sound_bgm_flags &= ~SOUND_BGM_FADE_IN_0;
    }
    if (mask & 8) {
        s_sound_bgm_fade_volume[1] = (f32)ADXT_GetOutVol(g_sound_streams->adxt[1]);
        s_sound_bgm_fade_step[1] = (400.0f + (f32)ADXT_GetOutVol(g_sound_streams->adxt[1])) / (f32)frames;
        if (mask & 0x40) {
            s_sound_bgm_fade_step[1] = (f32)((ADXT_GetOutVol(g_sound_streams->adxt[1]) + 600) / frames);
            step = (s32)s_sound_bgm_fade_step[1];
            s_sound_bgm_fade_step[1] = (f32)step;
            if (s_sound_bgm_fade_step[1] < 1.0f) {
                s_sound_bgm_fade_step[1] = 1.0f;
            }
        }
        g_sound_bgm_flags &= ~SOUND_BGM_FADE_IN_1;
    }
    for (part = 0; part < 4; part++) {
        level = sasnd_get_part_volume(part, (s32)0xA0100000) / frames;
        if (level <= 0) {
            level = 0;
        }
        s_sound_part_fade_step[part] = (u8)(level + 1);
    }
    if (s_sound_bgm_fade_step[0] < 0.0f) {
        s_sound_bgm_fade_step[0] = 1.0f;
    }
    if (s_sound_bgm_fade_step[1] < 0.0f) {
        s_sound_bgm_fade_step[1] = 1.0f;
    }
}

/* Posts a driver message (an effect) unless the race effects are muted or AX is short of voices. */
/* @orig main_rel 0x000A2D84 */
void sound_se_play(u32 msg) {
    if (s_sound_se_mute == 0 && s_sound_ax_voices <= 45) {
        sasnd_queue_put(msg);
    }
}

/* sound_se_play, also while the race effects are muted. */
/* @orig main_rel 0x000A2DC4 */
void sound_se_play_unmuted(u32 msg) {
    if (s_sound_ax_voices <= 45) {
        sasnd_queue_put(msg);
    }
}

/* A SE slot command (sasnd_se_command), only while g_sound_race_active. */
/* @orig main_rel 0x000A2DF4 */
void sound_se_send(u32 slot, u32 command, u32 value) {
    if (g_sound_race_active) {
        sasnd_se_command(slot, (s32)command, value);
    }
}

/* A driver part command (sasnd_send_command), only while g_sound_race_active. */
/* @orig main_rel 0x000A2E24 */
void sound_driver_command(s32 part, u32 command, s32 value) {
    if (g_sound_race_active) {
        sasnd_send_command((u16)part, (s32)command, (s16)value);
    }
}

/* Machine noise of the players' machine `car` (effect_car.c): 0xA9090B00 when `alt`, else the
 * noise of its model (custom machines: by the class of their part). */
/* @orig main_rel 0x000A2E5C */
void sound_car_machine_se(s32 car, s32 alt) {
    SoundPlayer* player;
    SelMachineModel* model;
    SelPartInfo info;
    s8 i;

    if (game_is_own_scene_or_replay() == 0) {
        return;
    }
    player = g_sound_players;
    for (i = 0; i < g_sound_player_count; i++, player++) {
        if (car != player->car || player->volume == 0) {
            continue;
        }
        sasnd_send_control(1, 0x10, 0xB0270000, player->volume);
        if (alt) {
            sound_se_play(0xA9090B00);
        } else if (car_get_machine((s8)car) > 0x28) {
            model = car_model_find_machine(car_get_machine((s8)car));
            sel_get_part_info(model->custom->records[2].part_id, &info);
            sound_se_play(s_sound_custom_se[(s16)(info.grade_class >> 1)]);
        } else {
            sound_se_play(s_sound_machine_se[car_get_machine((s8)car)]);
        }
    }
}

/* A hit of strength `force` on machine `car` (effect_car.c): an impact noise by strength when the
 * machine is a player's and no hit happened just before. */
/* @orig main_rel 0x000A2FC8 */
void sound_car_hit(s32 car, f32 force) {
    s32 found = 0;
    s32 index = 0;
    s32 i;
    u8 volume;
    f32 strength;

    for (i = 0; i < g_sound_player_count; i++) {
        if (car == g_sound_players[i].car) {
            index = i;
            found = 1;
        }
    }
    if (!found) {
        return;
    }
    volume = g_sound_players[index].volume;
    if (volume != 0 && s_sound_car_hit_counts[car][0] == 0) {
        if (car_get_flags(car) & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE)) {
            return;
        }
        sasnd_send_control(1, 0x10, 0xB0270000, volume);
        strength = force * 0.25f;
        strength = strength < 0.0f ? 0.0f : (strength > 1.0f ? 1.0f : strength);
        if (strength < 0.125f) {
            sound_se_play(0xA9090000);
        } else if (strength < 0.4f) {
            sound_se_play(0xA9090200);
        } else if (strength < 0.75f) {
            sound_se_play(0xA9090500);
        } else {
            sound_se_play(0xA9090600);
        }
    }
    s_sound_car_hit_counts[car][0]++;
    s_sound_car_hit_counts[car][1] = 0;
    if (s_sound_car_hit_counts[car][0] > 6) {
        s_sound_car_hit_counts[car][0] = 0;
    }
}

/* Pit area and brake effects of the players (sound_race_update; nothing unless game_is_own_scene_or_replay()).
 * Players without a machine (0xFF) or whose machine has CAR_FLAG_NO_INPUT or CAR_FLAG_NOT_PLAYER are skipped. In a
 * pit area (CAR_FLAG3_PIT) a player's car_volume goes to control 0xB007 (not with SOUND_SE_FADE_OUT) and the player
 * is counted; a held PAD_CONTROL_BRAKE_FULL is counted; a new PAD_CONTROL_BRAKE_FULL above 100 km/h outside race
 * state 0x28 plays 0xA9091500. Then 0xA9090C00 when the pit count is above s_sound_boost_count, 0xA9090D00 when
 * it falls to 0 from above, 0xA9091600 when the brake count falls to 0 from above; both counts are stored. */
/* @orig main_rel 0x000A31E4 */
void sound_race_input_update(void) {
    u8 boosting = 0;
    u8 braking = 0;
    s32 players;
    s32 i;
    u8 car;
    u32 car_flags;
    f32 speed;

    if (game_is_own_scene_or_replay() == 0) {
        return;
    }
    players = game_get_player_count();
    for (i = 0; i < players; i++) {
        car = g_sound_players[i].car;
        car_flags = sound_car_flags(car); /* port: SOUND_NO_CAR (0xA3240); its value is not used then */
        if (car == 0xFF || (car_flags & (CAR_FLAG_NO_INPUT | CAR_FLAG_NOT_PLAYER))) {
            continue;
        }
        if (car_get_flags3(car) & CAR_FLAG3_PIT) {
            if (!(g_sound_bgm_flags & SOUND_SE_FADE_OUT)) {
                sasnd_send_control(1, 7, 0xB0070000, g_sound_players[i].car_volume);
            }
            boosting++;
        }
        if (g_pad_control[i].flags & PAD_CONTROL_BRAKE_FULL) {
            braking++;
        }
        speed = car_get_speed(car);
        if ((g_pad_control_pressed[i] & PAD_CONTROL_BRAKE_FULL) && speed > 100.0f && game_get_race_state() != 0x28) {
            sasnd_send_control(1, 0x10, 0xB0270000, g_sound_players[i].volume);
            sound_se_play(0xA9091500);
        }
    }
    if (s_sound_boost_count < boosting) {
        sound_se_play(0xA9090C00);
    } else if (s_sound_boost_count > boosting && boosting == 0) {
        sound_se_play(0xA9090D00);
    }
    if (s_sound_brake_count > braking && braking == 0) {
        sound_se_play(0xA9091600);
    }
    s_sound_boost_count = (s8)boosting;
    s_sound_brake_count = (s8)braking;
}

/* Scraping along a wall with strength `force` (stcoli.c, effect_car.c): at most 3 noises per call. */
/* @orig main_rel 0x000A33F0 */
void sound_car_scrape(s32 car, f32 force) {
    SoundPlayer* player;
    s8 played = 0;
    s8 i;

    if (game_is_own_scene_or_replay() == 0) {
        return;
    }
    player = g_sound_players;
    for (i = 0; i < g_sound_player_count; i++, player++) {
        if (car != player->car) {
            continue;
        }
        if (played > 2) {
            return;
        }
        if (player->volume != 0 && s_sound_car_scrape_counts[car][0] == 0) {
            sasnd_send_control(1, 0x10, 0xB0270000, player->volume);
            if (force <= 0.1f) {
                sound_se_play(0xA9090200);
            } else if (force <= 0.2f) {
                sound_se_play(0xA9090200);
            } else {
                sound_se_play(0xA9090600);
            }
            played++;
        }
        s_sound_car_scrape_counts[car][0]++;
        s_sound_car_scrape_counts[car][1] = 0;
        if (s_sound_car_scrape_counts[car][0] > 6) {
            s_sound_car_scrape_counts[car][0] = 0;
        }
    }
}

/* Effect 0xA9091000 for a player's machine `car` with CAR_FLAG_STARTED (camera.c), unless the
 * player's remembered flags (g_sound_player_flags) have it already. */
/* @orig main_rel 0x000A358C */
void sound_car_flag_se(s32 car) {
    s32 i;

    if (game_is_own_scene_or_replay() == 0) {
        return;
    }
    for (i = 0; i < g_sound_player_count; i++) {
        if (car != g_sound_players[i].car || g_sound_players[i].volume == 0) {
            continue;
        }
        if ((car_get_flags(car) & CAR_FLAG_STARTED) && !(g_sound_player_flags[i] & CAR_FLAG_STARTED)) {
            sound_se_play(0xA9091000);
        }
    }
}

/* ---- part 2: positional machine sounds, voices, DVD error pause ------------------------------- */

/* port: the game stores floats with psq_st through the quantization registers mathutil_init set up
 * (GQR2 u8, GQR3 u16, GQR4 s8, no scale): the value is clamped to the range of the type, then
 * truncated. These helpers do the same. */
static u8 sound_quantize_u8(f32 x) {
    if (!(x > 0.0f)) {
        return 0;
    }
    if (x >= 255.0f) {
        return 255;
    }
    return (u8)x;
}

/* x as a u16: clamped to 0..65535, then truncated; 0 also for NaN. Caller: sound_car_position. */
static u16 sound_quantize_u16(f32 x) {
    if (!(x > 0.0f)) {
        return 0;
    }
    if (x >= 65535.0f) {
        return 65535;
    }
    return (u16)x;
}

/* x as an s8: clamped to -128..127, then truncated towards 0; -128 also for NaN. Caller: sound_car_doppler (its
 * coarse and fine pitch). */
static s8 sound_quantize_s8(f32 x) {
    if (!(x > -128.0f)) {
        return -128;
    }
    if (x >= 127.0f) {
        return 127;
    }
    return (s8)(s32)x;
}

/* The stereo position of a direction `angle` seen from the camera (yaw, 0: straight ahead; -0x40..0x40
 * before the callers clamp it): directions behind the camera mirror to the front. Inlined twice by
 * the game (sound_car_position, sound_se_play_at). */
static s32 sound_angle_to_pan(s16 angle) {
    s32 a = angle;

    if ((a < 0 ? -a : a) < 0x4000) {
        return (s32)(0.0039f * (f32)(-a));
    } else if (a > 0) {
        return (s32)(0.0039f * (f32)(-(0x8000 - a)));
    } else {
        return (s32)(0.0039f * (f32)(-(-0x8000 - a)));
    }
}

/* Number of the four contact points of a machine that slide sideways (CAR_CONTACT_FLAG_SCRAPE; inlined twice by the
 * game). */
static u8 sound_car_count_scraping(const Car* machine) {
    u8 count = 0;

    if (machine->contact_points[0].flags & CAR_CONTACT_FLAG_SCRAPE) {
        count = 1;
    }
    if (machine->contact_points[1].flags & CAR_CONTACT_FLAG_SCRAPE) {
        count++;
    }
    if (machine->contact_points[2].flags & CAR_CONTACT_FLAG_SCRAPE) {
        count++;
    }
    if (machine->contact_points[3].flags & CAR_CONTACT_FLAG_SCRAPE) {
        count++;
    }
    return count;
}

/* Effects for state changes of the machine `car` of player `player` (camera.c, every frame): car
 * flags that are new against g_sound_player_flags start their effect; 0xA9091B00 plays while
 * |Car.strafe_roll| >= 100 above 100 km/h. CAR_FLAG_NOT_PLAYER ends the checks early. */
/* @orig main_rel 0x000A3654 */
void sound_car_state_se(s32 car, s32 player) {
    Car* machine;
    f32 speed;
    u32 flags;
    u32 flags2;

    speed = car_get_speed(car);
    flags = car_get_flags(car);
    flags2 = (u32)car_get_flags2(car);
    if (g_sound_players[player].volume != 0) {
        if ((flags & CAR_FLAG_SPIN_ATTACK) && !(g_sound_player_flags[player] & CAR_FLAG_SPIN_ATTACK)) {
            sound_se_play(0xA9090E00);
        } else if ((flags & CAR_FLAG_SIDE_ATTACK) && !(g_sound_player_flags[player] & CAR_FLAG_SIDE_ATTACK)) {
            sound_se_play(0xA9091D00);
        } else if ((flags & CAR_FLAG_NO_INPUT) && !(g_sound_player_flags[player] & CAR_FLAG_NO_INPUT) &&
                   !(flags & CAR_FLAG_NOT_PLAYER)) {
            sound_se_play(0xA9091100);
        }
        if (flags & CAR_FLAG_BURNER_FLASH_LONG) {
            sound_se_play(0xA9091300);
        } else if (flags & CAR_FLAG_BURNER_FLASH) {
            sound_se_play(0xA9091400);
        }
        if (flags & CAR_FLAG_NOT_PLAYER) {
            return;
        }
        if ((flags & CAR_FLAG_FINISHED) && !(g_sound_player_flags[player] & CAR_FLAG_FINISHED)) {
            sound_se_play(0xA9091C00);
            sound_se_play(0xA9091600);
        }
        machine = car_get(car);
        if ((machine->strafe_roll < 0 ? -machine->strafe_roll : machine->strafe_roll) >= 100 &&
            s_sound_player_strafe_roll[player] == 0 && speed > 100.0f) {
            sound_se_play(0xA9091B00);
            s_sound_player_strafe_roll[player] = machine->strafe_roll;
        } else if ((machine->strafe_roll < 0 ? -machine->strafe_roll : machine->strafe_roll) < 100 &&
                   s_sound_player_strafe_roll[player] != 0) {
            sound_se_play(0xA9091C00);
            s_sound_player_strafe_roll[player] = 0;
        }
    }
    if ((flags & CAR_FLAG_NO_INPUT) && !(g_sound_player_flags[player] & CAR_FLAG_NO_INPUT)) {
        sound_se_play(0xA9091C00);
        sound_se_play(0xA9091600);
        s_sound_player_strafe_roll[player] = 0;
    }
    if ((flags2 & CAR_FLAG2_FALLEN) && ((g_main_loop_count + 1) & 7) == 0) {
        sound_se_play(0xA9092E00);
        sound_se_play(0xA9091200);
    }
}

/* Every race frame (sound_race_update): effect 0xA9090800 (0xA9090700 with CAR_FLAG_NOT_PLAYER) for a
 * player's machine with CAR_FLAG_LANDED above 5 km/h, at most every 7 frames while the flag stays. */
/* @orig main_rel 0x000A3A1C */
void sound_race_landing_update(void) {
    SoundPlayer* player = g_sound_players;
    u32 flags;
    s8* hits;
    s8* since;
    s32 level;
    u8 car;
    u8 volume;
    s8 i;

    for (i = 0; i < g_sound_player_count; i++, player++) {
        car = player->car;
        flags = sound_car_flags(car); /* port: SOUND_NO_CAR (0xA3A4C, 0xA3A60) */
        if ((flags & CAR_FLAG_LANDED) && sound_car_speed(car) > 5.0f) {
            volume = player->volume;
            /* port: through sound_car_counter, for SOUND_NO_CAR's entry (0xA3A80..0xA3B64) */
            hits = sound_car_counter(s_sound_car_landing_counts, SOUND_LANDING_COUNTS_ORIG, car, 0);
            since = sound_car_counter(s_sound_car_landing_counts, SOUND_LANDING_COUNTS_ORIG, car, 1);
            if (volume != 0 && *hits == 0) {
                if (flags & CAR_FLAG_NOT_PLAYER) {
                    sasnd_send_control(1, 0x10, 0xB0270000, volume);
                    sound_se_play(0xA9090700);
                } else {
                    level = volume + 0x32;
                    if (level < 1) {
                        level = 1;
                    } else if (level > 0x7F) {
                        level = 0x7F;
                    }
                    sasnd_send_control(1, 0x10, 0xB0270000, (u8)level);
                    sound_se_play(0xA9090800);
                }
            }
            (*hits)++;
            *since = 0;
            if (*hits > 6) {
                *hits = 0;
            }
        } else {
            /* port: through sound_car_counter, for SOUND_NO_CAR's entry (0xA3B68..0xA3BA0) */
            hits = sound_car_counter(s_sound_car_landing_counts, SOUND_LANDING_COUNTS_ORIG, car, 0);
            since = sound_car_counter(s_sound_car_landing_counts, SOUND_LANDING_COUNTS_ORIG, car, 1);
            (*since)++;
            if (*since > 60) {
                *hits = 0;
                *since = 60;
            }
        }
    }
}

/* Plays `msg` at the volume and stereo position of player `player`'s machine (bg_for.c). */
/* @orig main_rel 0x000A3BD8 */
void sound_player_se_play(s32 player, u32 msg) {
    SoundPlayer* p = &g_sound_players[player];
    s8 pan = p->pan;

    if (p->volume != 0) {
        sasnd_send_control(1, 0x10, 0xB0270000, p->volume);
        sasnd_send_control(1, 0x10, 0xB02A0000, pan);
        sound_se_play(msg);
    }
}

/* Effect 0xA9090F00 for the players' machine `car` (effect_car.c) when `kind` is 0, unless the
 * machine has CAR_FLAG_NO_INPUT or CAR_FLAG_NOT_PLAYER. */
/* @orig main_rel 0x000A3C78 */
void sound_car_event_se(s32 car, s32 kind) {
    SoundPlayer* player;
    s32 i;

    if (game_is_own_scene_or_replay() == 0) {
        return;
    }
    if (kind != 0) {
        return;
    }
    if (car_get_flags(car) & (CAR_FLAG_NO_INPUT | CAR_FLAG_NOT_PLAYER)) {
        return;
    }
    player = g_sound_players;
    for (i = 0; i < g_sound_player_count; i++, player++) {
        if (car == player->car && player->volume != 0) {
            sasnd_send_control(1, 0x10, 0xB0270000, player->volume);
            sound_se_play(0xA9090F00);
        }
    }
}

/* Where machine `car` is heard from the current camera (camera.c): returns its volume (0..127: by
 * distance up to 300, raised when it is faster than the machine the camera follows), and stores the
 * stereo position (`pan`, -0x40..0x3F; 0 in mono), how far it is behind the camera (`depth`,
 * -0x40..0x3F) and its level near the camera (`level`, 0..127 within 75). Split screens lower volume
 * and level. All 0 beyond 300. */
/* @orig main_rel 0x000A3D5C */
u8 sound_car_position(s32 car, s8* pan, s8* depth, u8* level) {
    Vec car_pos;
    Vec cam_pos;
    Vec local;
    s16 rot_x;
    s16 rot_y;
    s32 cam_car;
    s32 abs_y;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist2;
    f32 speed;
    f32 rel;
    f32 doppler;
    f32 atten;
    f32 vol;
    f32 near;
    u8 volume;

    /* squared distance from the current view's eye to the machine (90000 = 300 squared) */
    cam_car = camera_get_current_target();
    car_get_pos(car, &car_pos);
    camera_get_eye(camera_get_current_view(), &cam_pos);
    dx = cam_pos.x - car_pos.x;
    dy = cam_pos.y - car_pos.y;
    dz = cam_pos.z - car_pos.z;
    dist2 = ppc_len2(dx, dy, dz);
    if (dist2 > 90000.0f) {
        *pan = 0;
        *depth = 0;
        *level = 0;
        return 0;
    }
    /* the machine's position through matrix B (copied into matrix A), turned into angles: only rot_y is used
     * below */
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(&car_pos, &local);
    mathutil_vec_to_euler_xy(&local, &rot_x, &rot_y);
    /* doppler: rel = (speed - the followed machine's speed) / 1000, clamped to -1..1; 1 + sin(rel quarter turns)
     * (1..2) for rel 0 or more, 1 - sin(-rel quarter turns) (0..1) for rel below 0; 1 when the current view
     * follows no machine */
    speed = car_get_speed(car);
    if (cam_car != -1) {
        rel = 0.001f * (speed - car_get_speed(cam_car));
        rel = rel < -1.0f ? -1.0f : (rel > 1.0f ? 1.0f : rel);
        if (rel < 0.0f) {
            doppler = 1.0f - mathutil_sin((s16)(s32)(0.5f * (32768.0f * -rel)));
        } else {
            doppler = 1.0f + mathutil_sin((s16)(s32)(0.5f * (32768.0f * rel)));
        }
    } else {
        doppler = 1.0f;
    }
    /* atten = cos(dist2 / 90000 quarter turns): 1 at the eye down to 0 at 300; the volume is
     * 127 * doppler * atten * atten, clamped to 0..127 */
    atten = mathutil_sin((s16)(sound_quantize_u16(0.5f * (32768.0f * (dist2 / 90000.0f))) + 0x4000));
    vol = 127.0f * (doppler * (atten * atten));
    vol = vol < 0.0f ? 0.0f : (vol > 127.0f ? 127.0f : vol);
    /* level: 127 * (1 - dist2 / 5625) clamped to 0..127, 127 at the eye down to 0 at 75 */
    near = 1.0f - dist2 / 5625.0f;
    near = near < 0.0f ? 0.0f : (near > 1.0f ? 1.0f : near);
    near = 127.0f * near;
    /* with 2, 3 or 4 views both are scaled by 0.9, 0.85 or 0.8 */
    switch (camera_get_view_num()) {
        case 2:
            vol *= 0.9f;
            near *= 0.9f;
            break;
        case 3:
            vol *= 0.85f;
            near *= 0.85f;
            break;
        case 4:
            vol *= 0.8f;
            near *= 0.8f;
            break;
    }
    volume = sound_quantize_u8(vol);
    *level = sound_quantize_u8(near);
    *pan = (s8)sound_angle_to_pan(rot_y);
    /* depth = 0.0039 * (|rot_y| - 0x4000) truncated: -0x3F at rot_y 0, 0 at a quarter turn, 0x3F at a half turn */
    abs_y = rot_y < 0 ? -rot_y : rot_y;
    *depth = (s8)(s32)(0.0039 * (f64)(abs_y - 0x4000));
    *pan = *pan < -0x40 ? -0x40 : (*pan > 0x3F ? 0x3F : *pan);
    *depth = *depth < -0x40 ? -0x40 : (*depth > 0x3F ? 0x3F : *depth);
    if (OSGetSoundMode() == OS_SOUND_MODE_MONO) {
        *pan = 0;
    }
    return volume;
}

/* The two looping SE slots of player `player` (camera.c, every frame; `level`: the volume of the
 * machine from sound_car_position). Only one player of a split screen gets each slot: slot 6 the
 * first player whose machine has CAR_FLAG_AIRBORNE, slot 7 the first whose machine has a contact point that
 * slides sideways (CAR_CONTACT_FLAG_SCRAPE; player 0 for both with a single screen).
 * Slot 6 plays while the machine is faster than 5 km/h with CAR_FLAG_AIRBORNE (not CAR_FLAG_NO_INPUT /
 * CAR_FLAG_OFF_COURSE), keyed by Car.air_pitch (30 +- ...); it stops when the player's remembered
 * CAR_FLAG_AIRBORNE is gone or CAR_FLAG_NO_INPUT / CAR_FLAG_OFF_COURSE is new against g_sound_player_flags.
 * Slot 7 plays while a contact point slides sideways (CAR_CONTACT_FLAG_SCRAPE), keyed by SoundPlayer.slot7_key,
 * which follows 127 * g_sound_car_level[car] by one step per frame; effect 0xA9092900 marks the first frame.
 * CAR_FLAG_NO_INPUT skips the slot 7 part. */
/* @orig main_rel 0x000A4268 */
void sound_car_slot_update(s32 car, u32 car_flags, u32 player, u8 level) {
    SoundPlayer* p;
    Car* machine;
    u32 screens;
    u32 i;
    u32 skip_slot7;
    f32 key;
    u8 slot6_on = 0;
    u8 slot7_on = 0;
    u8 slot6_player;
    u8 slot7_player;
    u8 count;
    u8 target;
    u8 slot_key;
    s32 level7;

    screens = camera_get_view_num();
    if (!g_sound_race_active) {
        return;
    }
    slot6_player = 0;
    slot7_player = 0;
    if (screens > 1) {
        for (i = 0; i < screens; i++) {
            if (g_sound_players[i].car != 0xFF && (car_get_flags(g_sound_players[i].car) & CAR_FLAG_AIRBORNE)) {
                slot6_player = (u8)i;
                break;
            }
        }
        for (i = 0; i < screens; i++) {
            if (g_sound_players[i].car != 0xFF && sound_car_count_scraping(car_get(g_sound_players[i].car)) != 0) {
                slot7_player = (u8)i;
                break;
            }
        }
    }
    if (slot6_player == player) {
        slot6_on = 1;
    }
    if (slot7_player == player) {
        slot7_on = 1;
    }
    machine = car_get(car);
    p = &g_sound_players[player];

    if (slot6_on) {
        if (car_get_speed(car) > 5.0f && game_is_own_scene_or_replay() != 0 &&
            !(car_flags & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE)) && (car_flags & CAR_FLAG_AIRBORNE)) {
            if (machine->air_pitch < 0.0f) {
                key = 30.0f - -0.6f * machine->air_pitch;
            } else {
                key = 30.0f + 1.6166667f * machine->air_pitch;
            }
            sound_se_send(6, 0xA6000000, sound_quantize_u8(key));
            sound_se_send(6, 0xA5100000, level);
            p->flags |= SOUND_PLAYER_SLOT6_ON;
        }
        if (!(g_sound_player_flags[player] & CAR_FLAG_AIRBORNE) ||
            ((car_flags & CAR_FLAG_NO_INPUT) && !(g_sound_player_flags[player] & CAR_FLAG_NO_INPUT)) ||
            ((car_flags & CAR_FLAG_OFF_COURSE) && !(g_sound_player_flags[player] & CAR_FLAG_OFF_COURSE))) {
            if (p->flags & SOUND_PLAYER_SLOT6_ON) {
                sound_se_send(6, 0xA6000000, 0);
                sound_se_send(6, 0xA5100000, 0);
                p->flags &= ~SOUND_PLAYER_SLOT6_ON;
            }
        }
    }

    skip_slot7 = car_flags & CAR_FLAG_NO_INPUT;
    if (skip_slot7) {
        return;
    }
    count = sound_car_count_scraping(machine);
    if (count != 0) {
        target = sound_quantize_u8(127.0f * g_sound_car_level[car]);
        slot_key = p->slot7_key;
        if (slot_key < target) {
            slot_key++;
        } else if (slot_key > target) {
            slot_key--;
        }
        p->slot7_key = slot_key > 0x7F ? 0x7F : slot_key;
        if (s_sound_player_scrape_count[player] == 0) {
            sasnd_send_control(1, 0x10, 0xB0270000, p->volume);
            sound_se_play(0xA9092900);
        }
        s_sound_player_scrape_count[player] = count;
    } else {
        /* the original stores 0, then "decrements while > 0" (folded away); s_sound_player_scrape_count is
         * not reset here */
        p->slot7_key = 0;
    }
    if (slot7_on) {
        if (count != 0) {
            level7 = level + 0x32;
            if (level7 < 1) {
                level7 = 1;
            } else if (level7 > 0x7F) {
                level7 = 0x7F;
            }
            /* skip_slot7 is always 0 here (the function returned above); the test is in the original */
            if (skip_slot7 && (p->flags & SOUND_PLAYER_SLOT7_ON)) {
                sound_se_send(7, 0xA6000000, 0);
                sound_se_send(7, 0xA5100000, 0);
                p->flags &= ~SOUND_PLAYER_SLOT7_ON;
            } else {
                sound_se_send(7, 0xA6000000, p->slot7_key);
                sound_se_send(7, 0xA5100000, (u8)level7);
                p->flags |= SOUND_PLAYER_SLOT7_ON;
            }
        } else if (p->flags & SOUND_PLAYER_SLOT7_ON) {
            sound_se_send(7, 0xA6000000, 0);
            sound_se_send(7, 0xA5100000, 0);
            p->flags &= ~SOUND_PLAYER_SLOT7_ON;
        }
    }
}

/* The engine pitch of player `player`'s machine as heard from camera `camera` (camera.c): a Doppler
 * shift from the speeds of the machine and of the camera (both clamped near the speed of sound
 * 1225 km/h) on a base of 220 + 1.73 * `engine`. *coarse gets semitones (-3..32), *fine the rest in
 * 1/64 semitone (-0x40..0x3F). While the machine moves away from the camera the pitch only falls by
 * one semitone per frame, unless SOUND_PLAYER_PITCH_NOW is set. */
/* @orig main_rel 0x000A47F4 */
void sound_car_doppler(s32 player, u8 engine, u8 camera, s8* coarse, s8* fine) {
    SoundPlayer* p = &g_sound_players[player];
    Vec car_pos;
    Vec car_prev;
    Vec cam_pos;
    Vec cam_prev;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 speed;
    f32 cam_speed;
    f32 dist_prev;
    f32 dist_now;
    f32 diff;
    f32 abs_diff;
    f32 freq;
    f32 car_term;
    f32 cam_term;
    f32 factor;
    f32 pitch;
    s32 approaching;
    s32 cam_faster;
    s16 cam_car;
    s8 cam_state;
    u8 car;

    car = p->car;
    car_get_pos(car, &car_pos);
    car_get_prev_pos(car, &car_prev);
    speed = car_get_speed(car);
    camera_get_eye(camera, &cam_pos);
    camera_get_prev_eye(camera, &cam_prev);
    dx = cam_pos.x - cam_prev.x;
    dy = cam_pos.y - cam_prev.y;
    dz = cam_pos.z - cam_prev.z;
    /* camera speed in km/h: distance per frame * 60 * 3.6 */
    cam_speed = (f32)(216.0 * mathutil_sqrt(ppc_len2(dx, dy, dz)));
    /* squared distances between the machine and the eye at their previous positions and now: approaching while
     * it has not grown */
    dx = car_prev.x - cam_prev.x;
    dy = car_prev.y - cam_prev.y;
    dz = car_prev.z - cam_prev.z;
    dist_prev = ppc_len2(dx, dy, dz);
    dx = car_pos.x - cam_pos.x;
    dy = car_pos.y - cam_pos.y;
    dz = car_pos.z - cam_pos.z;
    dist_now = ppc_len2(dx, dy, dz);
    approaching = dist_now <= dist_prev ? 1 : 0;
    cam_faster = cam_speed > speed ? 1 : 0;
    diff = cam_speed - speed;
    /* the base frequency from `engine`; the speeds are clamped to 1025 (machine) and 925 (camera) for the terms
     * 1225 - speed (cam_faster and diff use them before the clamps) */
    freq = 220.0f + 1.7322835f * (f32)engine;
    if (speed >= 1025.0f) {
        speed = 1025.0f;
    }
    if (cam_speed >= 925.0f) {
        cam_speed = 925.0f;
    }
    car_term = 1225.0f - speed;
    cam_term = 1225.0f - cam_speed;
    /* factor 1 while the current view follows this machine outside camera mode 9, or with cam_faster; else
     * 50 / |diff| when |diff| is above 50, 1 up to 50 */
    cam_car = camera_get_current_target();
    cam_state = camera_get_mode();
    if (cam_car == car && cam_state != 9) {
        factor = 1.0f;
    } else if (cam_faster) {
        factor = 1.0f;
    } else {
        abs_diff = fabsf(diff);
        if (abs_diff > 50.0f) {
            factor = 50.0f / abs_diff;
        } else {
            factor = 1.0f;
        }
    }
    pitch = 0.01f * (f32)((f64)(freq * (cam_term / (car_term * factor)) - freq) / 1.0594631);
    pitch = pitch < -3.0f ? -3.0f : (pitch > 32.0f ? 32.0f : pitch);
    /* approaching or SOUND_PLAYER_PITCH_NOW: the new pitch is stored; else the stored one minus 1, clamped */
    if (approaching | (p->flags & SOUND_PLAYER_PITCH_NOW)) {
        p->pitch = pitch;
    } else {
        pitch = p->pitch - 1.0f;
        pitch = pitch < -3.0f ? -3.0f : (pitch > 32.0f ? 32.0f : pitch);
        p->pitch = pitch;
    }
    /* the pitch in whole steps and the rest in 1/64 steps, both truncated towards 0, then clamped */
    *coarse = sound_quantize_s8(pitch);
    *fine = sound_quantize_s8((pitch - (f32)*coarse) / 0.015625f);
    *coarse = *coarse < -3 ? -3 : (*coarse > 0x20 ? 0x20 : *coarse);
    *fine = *fine < -0x40 ? -0x40 : (*fine > 0x3F ? 0x3F : *fine);
}

/* Course effects of the players' machine `car` (camera.c): 0xA9061800 while CarCourse.wrong_way and
 * wrong_way_changed are both set, 0xA9092000 with CAR_FLAG_NEW_LAP; nothing with CAR_FLAG_NO_INPUT,
 * CAR_FLAG_OFF_COURSE or CAR_FLAG_FINISHED. `player` is not used. */
/* @orig main_rel 0x000A4BC8 */
void sound_car_course_se(s32 car, s32 player, CarCourse* course) {
    u32 flags;

    (void)player;
    flags = car_get_flags(car);
    car_get(car); /* the result is not used */
    if (flags & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE | CAR_FLAG_FINISHED)) {
        return;
    }
    if (course->wrong_way != 0 && course->wrong_way_changed != 0) {
        sound_se_play(0xA9061800);
    }
    if (flags & CAR_FLAG_NEW_LAP) {
        sound_se_play(0xA9092000);
    }
}

/* The finish state of machine `car` (bg_win.c): on a change to 2 the cheer of the machine the camera
 * follows; on a change to 3 the announcer (0xA9062200, or in the ghost mode of game_get_race_kind() == 2 a
 * line by the ghost result ghost_get_result(): 1 -> 0xA9064E00, 3 -> 0xA9064F00, else nothing and the
 * state is not stored). States 0 and >= 4 are not stored either. */
/* @orig main_rel 0x000A4C9C */
void sound_car_goal_state(s32 car, u8 state) {
    s16 cam_car;

    cam_car = camera_get_current_target();
    if (state == s_sound_car_goal_state[car][0]) {
        return;
    }
    sasnd_send_control(1, 2, 0xB0270000, 0x7F);
    switch (state) {
        case 1:
            s_sound_car_goal_state[car][0] = state;
            break;
        case 2:
            sound_machine_cheer(cam_car);
            s_sound_car_goal_state[car][0] = state;
            break;
        case 3:
            if (game_get_race_kind() == 2 && ghost_get_count() != 0) {
                if (ghost_get_result() == 1) {
                    sound_se_play_unmuted(0xA9064E00);
                    s_sound_car_goal_state[car][0] = state;
                } else if (ghost_get_result() == 3) {
                    sound_se_play_unmuted(0xA9064F00);
                    s_sound_car_goal_state[car][0] = state;
                }
            } else {
                sound_se_play_unmuted(0xA9062200);
                s_sound_car_goal_state[car][0] = state;
            }
            break;
    }
}

/* Stops the looping race effects (sound_fade_update, when the SE fade-out ends). */
/* @orig main_rel 0x000A4DF4 */
void sound_race_se_stop_loops(void) {
    sound_se_play(0xA9091200);
    sound_se_play(0xA9091600);
    sound_se_play(0xA9091C00);
    sound_se_play(0xA9092400);
    sound_se_play(0xA9092E00);
    sound_se_play(0xA9090D00);
}

/* The start countdown (game.c): on a change of `count` the beep 0xA9091A00 and the announcer's
 * "3", "2", "1", "GO" (count 3..0). */
/* @orig main_rel 0x000A4F18 */
void sound_race_countdown(u8 count) {
    if (count != g_sound_countdown) {
        sasnd_send_control(1, 0x10, 0xB0270000, 0x7F);
        switch (count) {
            case 0:
                sound_se_play(0xA9091A00);
                sound_se_play(0xA9060300);
                break;
            case 1:
                sound_se_play(0xA9091A00);
                sound_se_play(0xA9060200);
                break;
            case 2:
                sound_se_play(0xA9091A00);
                sound_se_play(0xA9060100);
                break;
            case 3:
                sound_se_play(0xA9091A00);
                sound_se_play(0xA9060000);
                break;
        }
    }
    g_sound_countdown = count;
}

/* The pilot's voice for machine id `machine` on the machine select (sel module); custom machines
 * (ids above 0x28) get 0xA9100700. */
/* @orig main_rel 0x000A50C8 */
void sound_pilot_voice_select(s32 machine) {
    u32 msg;

    if (machine > 0x28) {
        msg = 0xA9100700;
    } else {
        msg = s_sound_pilot_voices[machine][0];
    }
    sasnd_send_control(2, 0xF, 0xB0270000, 0x7F);
    sound_se_play(msg);
}

/* The pilot's voice for machine id `machine` in the pilot points screen (pilotpoint module); nothing
 * for custom machines. */
/* @orig main_rel 0x000A514C */
void sound_pilot_voice_point(s32 machine) {
    u32 msg;

    if (machine > 0x28) {
        return;
    }
    msg = s_sound_pilot_voices[machine][1];
    sasnd_send_control(2, 0xF, 0xB0270000, 0x7F);
    sound_se_play(msg);
}

/* Voice `index` (0..6) of the sel module. */
/* @orig main_rel 0x000A51C8 */
void sound_sel_voice(s16 index) {
    u32 msg;

    if (index > 6) {
        return;
    }
    /* port: the table has 6 entries; for index 6 the console reads the next .rodata word, which is
     * s_sound_rank_voices[0] */
    msg = index < SOUND_SEL_VOICE_NUM ? s_sound_sel_voices[index] : s_sound_rank_voices[0];
    sasnd_send_control(2, 0xF, 0xB0270000, 0x7F);
    sound_se_play(msg);
}

/* The announcer's rank `rank` (0..29: s_sound_rank_voices; bg_win.c), also while the race effects
 * are muted. */
/* @orig main_rel 0x000A5244 */
void sound_rank_voice(u8 rank) {
    u32 msg;

    if (rank > 0x1D) {
        return;
    }
    msg = s_sound_rank_voices[rank];
    sasnd_send_control(1, 2, 0xB0270000, 0x7F);
    sound_se_play_unmuted(msg);
}

/* The announcer says `number` (1..30; sel_static_disp.c). */
/* @orig main_rel 0x000A52B0 */
void sound_number_voice(u8 number) {
    u32 msg;

    if (number > 0x1E) {
        return;
    }
    /* port: for number 0 the console reads the word before the table, which is
     * s_sound_rank_voices[29] */
    msg = number == 0 ? s_sound_rank_voices[SOUND_RANK_VOICE_NUM - 1] : s_sound_number_voices[number - 1];
    sasnd_send_control(1, 0xF, 0xB0270000, 0x7F);
    sound_se_play(msg);
}

/* Sets the remembered slider value of player `player` without a sound (sel and winning modules). */
/* @orig main_rel 0x000A5330 */
void sound_slider_set(u8 value, s16 player) { s_sound_slider[player] = value; }

/* port: byte `index` of s_sound_slider (0..SOUND_SLIDER_NUM-1), for the port's tests (sound_car_counter). */
u8 sound_slider_get(s16 index) { return s_sound_slider[index]; }

/* The machine-settings slider of player `player` moved to `value` (archive.c): a tick 0xA9010300 for
 * every multiple of 10 of the values value, value - 1, ... (as many as the slider moved). */
/* @orig main_rel 0x000A5344 */
void sound_slider_update(u8 value, s16 player) {
    s32 i;

    if (s_sound_slider[player] > value) {
        for (i = 0; i < s_sound_slider[player] - value; i++) {
            if ((value - i) % 10 == 0) {
                sound_se_play(0xA9010300);
            }
        }
    } else if (s_sound_slider[player] < value) {
        for (i = 0; i < value - s_sound_slider[player]; i++) {
            if ((value - i) % 10 == 0) {
                sound_se_play(0xA9010300);
            }
        }
    }
    s_sound_slider[player] = value;
}

/* The cheer for machine `car` (-1: none) when it finishes (sound_car_goal_state). */
/* @orig main_rel 0x000A5470 */
void sound_machine_cheer(s32 car) {
    u32 msg;
    s8 machine;

    if (car == -1) {
        return;
    }
    machine = car_get_machine((s8)car);
    /* port: the console indexes the table without a bounds check, so custom machines (ids from 0x29
     * on, archive.c) read past its end. Id 0x29 reads the next .rodata word, sound_se_play_at's
     * 250000.0f (0x48742400, bit 31 clear: sasnd_queue_put rejects it); higher ids read prog.c's
     * pointer table s_prog_messages (relocated addresses that depend on where main.rel was loaded).
     * The port reproduces id 0x29 exactly and uses no message for every other id outside the table. */
    if (machine >= 0 && machine < SOUND_MACHINE_CHEER_NUM) {
        msg = s_sound_machine_cheer[machine];
    } else if (machine == SOUND_MACHINE_CHEER_NUM) {
        msg = SOUND_MACHINE_CHEER_PAST_END;
    } else {
        msg = 0;
    }
    sasnd_send_control(1, 0x10, 0xB0270000, 0x7F);
    if (msg != 0) {
        sound_se_play(msg);
    }
}

/* Every race frame (sound_race_update): 120 frames after bit 0x1 of g_sound_race_flags was set,
 * the announcer's 0xA9065100, and the bit is cleared. Stands still while the race effects are
 * muted. */
/* @orig main_rel 0x000A54FC */
void sound_race_delayed_se_update(void) {
    if (!(g_sound_race_flags & 1)) {
        return;
    }
    if (s_sound_se_mute != 0) {
        return;
    }
    g_sound_delayed_se_frames++;
    if (g_sound_delayed_se_frames == 120) {
        sound_se_play(0xA9065100);
        g_sound_delayed_se_frames = 0;
        g_sound_race_flags &= ~1u;
    }
}

/* Called every race frame by sound_race_update; empty. */
/* @orig main_rel 0x000A5590 */
void sound_race_update_empty(void) {}

/* Plays `msg` at position `pos` of the course (effect_car.c, bg_for.c): volume by distance from the
 * camera (0 at 500), stereo position by direction; nothing beyond 500. */
/* @orig main_rel 0x000A5594 */
void sound_se_play_at(u32 msg, const Vec* pos) {
    Vec cam_pos;
    Vec local;
    s16 rot_x;
    s16 rot_y;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist2;
    f32 level;
    s32 pan;
    u8 volume;

    camera_get_eye(camera_get_current_view(), &cam_pos);
    dx = cam_pos.x - pos->x;
    dy = cam_pos.y - pos->y;
    dz = cam_pos.z - pos->z;
    dist2 = ppc_len2(dx, dy, dz);
    if (dist2 > 250000.0f) {
        return;
    }
    mathutil_mtxA_from_mtxB();
    mathutil_mtxA_tf_point(pos, &local);
    mathutil_vec_to_euler_xy(&local, &rot_x, &rot_y);
    level = 1.0f - dist2 / 250000.0f;
    level = level < 0.0f ? 0.0f : (level > 1.0f ? 1.0f : level);
    volume = sound_quantize_u8(127.0f * level);
    pan = (s8)sound_angle_to_pan(rot_y);
    pan = (s8)(pan < -0x40 ? -0x40 : (pan > 0x3F ? 0x3F : pan));
    if (OSGetSoundMode() == OS_SOUND_MODE_MONO) {
        pan = 0;
    }
    sasnd_send_control(1, 0x10, 0xB0270000, volume);
    sasnd_send_control(1, 0x10, 0xB02A0000, (s8)pan);
    sound_se_play(msg);
    sasnd_send_control(1, 0x10, 0xB02A0000, 0);
}

/* s_sound_seq_marker: the driver sent sequence marker 0x24 this frame (live_camera.c). */
/* @orig main_rel 0x000A5848 */
u8 sound_get_seq_marker(void) { return s_sound_seq_marker; }

/* Sets the sequence marker flag that sound_get_seq_marker returns; live_camera_update sets 0 when it changes
 * the shot. Caller: live_camera_update. */
/* @orig main_rel 0x000A5858 */
void sound_set_seq_marker(u8 value) { s_sound_seq_marker = value; }

/* A DVD error screen opens (_prolog.c main_dvderr_begin): pauses the playing music streams and,
 * in a race (game_is_race_active), the driver parts. */
/* @orig main_rel 0x000A5864 */
void sound_dvd_error_pause(void) {
    if (g_sound_streams == NULL) {
        return;
    }
    if (g_sound_streams->adxt[0] != NULL && ADXT_GetStat(g_sound_streams->adxt[0]) == ADXT_STAT_PLAYING &&
        ADXT_GetStatPause(g_sound_streams->adxt[0]) == 0) {
        ADXT_Pause(g_sound_streams->adxt[0], 1);
    }
    if (g_sound_streams->adxt[1] != NULL && ADXT_GetStat(g_sound_streams->adxt[1]) == ADXT_STAT_PLAYING &&
        ADXT_GetStatPause(g_sound_streams->adxt[1]) == 0) {
        ADXT_Pause(g_sound_streams->adxt[1], 1);
    }
    if (game_is_race_active() != 0) {
        sound_driver_command(0x10, 0xA0000300, 0);
        sound_driver_command(0x10, 0xA0000400, 0);
        sound_driver_command(0, 0xA0020000, 0);
    }
}

/* The DVD error screen closes (_prolog.c main_dvderr_end): resumes what sound_dvd_error_pause
 * paused. Stream 1 stays paused in a race while the final-lap music waits for its sequence marker
 * (s_sound_seq_marker_latched). */
/* @orig main_rel 0x000A59AC */
void sound_dvd_error_resume(void) {
    if (g_sound_streams == NULL) {
        return;
    }
    if (g_sound_streams->adxt[0] != NULL && ADXT_GetStat(g_sound_streams->adxt[0]) == ADXT_STAT_PLAYING &&
        ADXT_GetStatPause(g_sound_streams->adxt[0]) != 0) {
        ADXT_Pause(g_sound_streams->adxt[0], 0);
    }
    if (game_is_race_active() == 0 || s_sound_seq_marker_latched == 0) {
        if (g_sound_streams->adxt[1] != NULL && ADXT_GetStat(g_sound_streams->adxt[1]) == ADXT_STAT_PLAYING &&
            ADXT_GetStatPause(g_sound_streams->adxt[1]) != 0) {
            ADXT_Pause(g_sound_streams->adxt[1], 0);
        }
    }
    if (game_is_race_active() != 0) {
        sound_driver_command(0, 0xA0030000, 0);
    }
}
