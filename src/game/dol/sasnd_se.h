/* sasnd_se.h - sasnd sound-effect slots (main.dol 0x8006060C-0x800632FF, sasnd_se.c; see sasnd.h):
 * 16 slots that each play one sound effect of a bank (several tracks keyed together), driven by the
 * driver commands 0xA5xx-0xA7xx (built by sasnd_se_command). Declares the sound-effect records of a bank, the slot
 * state and the entry points sasnd.c, sasnd_voice.c and main.rel's sound.c call.
 * No UNIT_ define: the functions are in the function database's unit "?".
 * More: docs/AUDIO.md ("sasnd sound-effect banks"). */
/* Subsystem document: docs/game/sound.md */
#ifndef FZGX_DOL_SASND_SE_H
#define FZGX_DOL_SASND_SE_H

#include "game.h"
#include "dol/sasnd.h"

#define SASND_SE_SLOTS 16
#define SASND_SE_TRACKS 16

/* Sound-effect commands: a message without its slot (bits 16-19) and value (bits 8-14), as sasnd_se_command
 * takes it. */
#define SASND_SE_CMD_PROGRAM 0xA5000000u  /* the slot's sound effect (sasnd_se_command: bank in value bits 8-14) */
#define SASND_SE_CMD_VOLUME 0xA5100000u
#define SASND_SE_CMD_PAN 0xA5200000u
#define SASND_SE_CMD_SPAN 0xA5300000u
#define SASND_SE_CMD_AUX_A 0xA5400000u
#define SASND_SE_CMD_AUX_B 0xA5500000u
#define SASND_SE_CMD_BANK 0xA5700000u     /* SasndSeSlot.bank_id */
#define SASND_SE_CMD_KEY 0xA6000000u      /* key on (value 0: key off) */
#define SASND_SE_CMD_KEY_HIGH 0xA6100000u /* key on of keys 0x80-0xFF */
#define SASND_SE_CMD_PITCH 0xA7000000u
#define SASND_SE_CMD_FINE 0xA7100000u
#define SASND_SE_CMD_SLOT_DB 0xA7200000u  /* se_slot_volume = se_slot_volume_next (0.1 dB) */

/* SasndSeTrack.flags */
#define SASND_SE_TRACK_NEW_VOICES 0x02 /* a key-on while the track plays starts new voices (else retunes) */
#define SASND_SE_TRACK_KEEP 0x01       /* with SASND_SE_TRACK_NEW_VOICES: such a key-on does nothing */

/* SasndSeTrackState.state */
#define SASND_SE_TRACK_IDLE 0
#define SASND_SE_TRACK_PLAYING 1

/* Curves of a sound-effect track (SasndSeTrack.curves). */
#define SASND_SE_CURVE_VOLUME 0
#define SASND_SE_CURVE_PAN 1
#define SASND_SE_CURVE_SPAN 2
#define SASND_SE_CURVE_PITCH 3
#define SASND_SE_CURVE_AUX_A 4
#define SASND_SE_CURVE_AUX_B 5

/* A curve over the key: segments up to `key_hi`, each a line from the first key of the segment. */
typedef struct SasndSeCurveRef {
    u8 count;  /* segments */
    u8 offset; /* from SasndSeTrack.curves */
} SasndSeCurveRef;

/* Segment of the volume/pan/span/aux curves (4 bytes). */
typedef struct SasndSeSegment {
    /* 0x0 */ u8 key_hi;
    /* 0x1 */ u8 base;
    /* 0x2 */ u8 slope[2]; /* be s16, 1/256 per key */
} SasndSeSegment;

/* Segment of the pitch curve (6 bytes). */
typedef struct SasndSePitchSegment {
    /* 0x0 */ u8 key_hi;
    /* 0x1 */ u8 unused_01; /* not used by the game */
    /* 0x2 */ u8 base[2];  /* be u16, 0xC00 = no transposition, 1/32 semitone */
    /* 0x4 */ u8 slope[2]; /* be s16, 1/256 per key */
} SasndSePitchSegment;

/* A track of a sound effect in the bank (big-endian, variable size). */
typedef struct SasndSeTrack {
    /* 0x00 */ u8 size;       /* bytes of this record (the next track follows) */
    /* 0x01 */ u8 mix_mode;   /* MIXInitChannel mode */
    /* 0x02 */ u8 wave_id[2]; /* be16, as SasndTone.wave_id */
    /* 0x04 */ u8 key_lo;     /* keys the track plays on */
    /* 0x05 */ u8 key_hi;
    /* 0x06 */ u8 unused_06; /* not used by the game */
    /* 0x07 */ u8 release_time; /* frames */
    /* 0x08 */ u8 fader;        /* index of the fader table */
    /* 0x09 */ u8 unused_09; /* not used by the game */
    /* 0x0A */ u8 flags; /* SASND_SE_TRACK_* */
    /* 0x0B */ u8 unused_0B; /* not used by the game */
    /* 0x0C */ SasndSeCurveRef curves[6]; /* SASND_SE_CURVE_* */
} SasndSeTrack;

/* A sound effect of the bank (big-endian): this header, then its tracks (variable-size records, the
 * next one SasndSeTrack.size bytes after the previous). */
typedef struct SasndSeDesc {
    /* 0x0 */ u8 last_track; /* index of the last track */
    /* 0x1 */ u8 unk_01;    /* copied to SasndSeSlot.unk_0D */
    /* 0x2 */ u8 volume;   /* SasndSeSlot.volume2 */
    /* 0x3 */ u8 priority; /* AX priority of its voices - 0x15 */
    /* 0x4 */ u8 unused_04[4]; /* not used by the game */
    /* 0x8 */ SasndSeTrack first_track;
} SasndSeDesc;

/* The bank's sound-effect table (SASND_TBLD_SE_TABLE, big-endian). */
typedef struct SasndSeTable {
    /* 0x0 */ u8 last_index[4]; /* byte 0: index of the last sound effect (the driver does not read it) */
    /* 0x4 */ u8 desc_offset[][4]; /* be u32 per sound effect: its SasndSeDesc, from the table start */
} SasndSeTable;

/* The bank's velocity curves (SASND_TBLD_CURVES, big-endian); sound effects use curve
 * SASND_SE_VELOCITY_CURVE. */
#define SASND_SE_VELOCITY_CURVE 1
#define SASND_SE_VELOCITY_LEVELS 128
typedef struct SasndSeVelocityCurves {
    /* 0x0 */ u8 unused_00[4]; /* not used by the game */
    /* 0x4 */ u8 curve[][SASND_SE_VELOCITY_LEVELS]; /* level (0-255, 255 = 0 dB) by velocity */
} SasndSeVelocityCurves;

/* Playback state of one track of a slot. */
typedef struct SasndSeTrackState {
    /* 0x0 */ u8 state;    /* SASND_SE_TRACK_IDLE / _PLAYING */
    /* 0x1 */ u8 flags;    /* SasndSeTrack.flags */
    /* 0x2 */ u8 voice[2]; /* 0xFF none (voice[1]: right channel of a stereo wave) */
} SasndSeTrackState;

/* A sound-effect slot (main.dol s_se_slots[16]). */
typedef struct SasndSeSlot {
    /* 0x00 */ u8 bank; /* bank slot of the sound effect, 0xFF free */
    /* 0x01 */ u8 active;
    /* 0x02 */ u8 bank_id; /* selects the bank by SasndBank.id_se (SASND_SE_CMD_BANK) */
    /* 0x03 */ u8 volume;  /* SASND_SE_CMD_VOLUME */
    /* 0x04 */ u8 pan;     /* SASND_SE_CMD_PAN, centred on 0x40 */
    /* 0x05 */ u8 span;    /* SASND_SE_CMD_SPAN */
    /* 0x06 */ u8 aux_a;   /* SASND_SE_CMD_AUX_A */
    /* 0x07 */ u8 aux_b;   /* SASND_SE_CMD_AUX_B */
    /* 0x08 */ u8 unused_08; /* not used by the game */
    /* 0x09 */ u8 pitch;      /* SASND_SE_CMD_PITCH, semitones centred on 0x40 */
    /* 0x0A */ u8 fine;       /* SASND_SE_CMD_FINE, 1/64 semitone centred on 0x40 */
    /* 0x0B */ u8 key;        /* the key playing, 0 none */
    /* 0x0C */ u8 last_track; /* index of the last track of the sound effect */
    /* 0x0D */ u8 unk_0D;   /* SasndSeDesc.unk_01 of the sound effect, never read */
    /* 0x0E */ u8 volume2;  /* the sound effect's volume */
    /* 0x0F */ u8 priority; /* AX priority of its voices */
    /* 0x10 */ SasndSeTrack* tracks;
    /* 0x14 */ SasndSeTrackState track[SASND_SE_TRACKS];
} SasndSeSlot; /* size = 0x54 (console) */

void sasnd_se_stop_bank(u32 bank);
void sasnd_se_voice_unlink(u32 voice);
void sasnd_se_stop_all(void);
void sasnd_se_execute_message(void);
s32 sasnd_se_command(u32 slot, s32 command, u32 value);
void sasnd_se_init(void);

#endif
