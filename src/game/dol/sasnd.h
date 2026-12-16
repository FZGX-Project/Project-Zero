/* sasnd.h - "sasnd" (Sega's GameCube sound driver, "sasnd Ver 1.13h Build:Jul  1 2003", main.dol
 * 0x8005C298-0x8006A3DB): MIDI-style voice playback of the sound-effect banks (gcax PACK*.bin) on
 * AX voices, the sound-effect slots, aux effects (AXFX) and the bank loader.
 *
 * The driver was built from at least three translation units (each keeps its own copy of the level
 * tables and its own float constants); they are kept apart here:
 *   sasnd_voice.c  0x8005C298-0x800605FF  voices, key-on, MIDI messages        (dol/sasnd_voice.h)
 *   sasnd_se.c     0x8006060C-0x800632FF  sound-effect slots (s_se_slots)      (dol/sasnd_se.h)
 *   sasnd.c        0x8006331C-0x8006A3DB  system: init, aux effects, bank loader (this header)
 * The original file names are not known.
 * This header declares the bank data layouts, the driver state (SasndWork, g_sasnd_work) and the entry points the
 * game calls: sasnd_init / sasnd_quit, sasnd_update (from the game's AX frame callback), sasnd_queue_put,
 * sasnd_send_command / sasnd_send_control, the bank loader (sasnd_bank_load, sasnd_bank_unload; sasnd_se_command
 * is in sasnd_se.h); main.rel's sound.c is the caller (camera.c, game.c and winning.c send a few messages too).
 * More in docs/AUDIO.md ("sasnd sound-effect banks").
 * 0x8005C298-0x8005DB67 is classified "cri" (unit RNARES_Create) in the function database although
 * it is sasnd code (docs/AUDIO.md); its functions are declared in sasnd_voice.h.
 *
 * Messages: the driver is driven by 32-bit MIDI-like messages (sasnd_execute_message):
 *   bits 24-31 status (0x80 note off, 0x90 note on, 0xA0-0xAF driver commands, 0xB0 control change,
 *              0xC0 program change, 0xE0 pitch bend; low nibble = channel slot 0..15)
 *   bits 16-23 data 1 (note / controller / command), bits 8-15 data 2 (velocity / value)
 *   bits 0-3   part (bank slot 0..15), bit 4 all parts, bit 6 (driver commands) do not forward.
 * Bank data (the TBLD chunk of a PACK file) stays in main memory exactly as read from the disc
 * (big-endian); the driver reads it through the byte-layout structs below with read_be_*. */
/* Subsystem document: docs/game/sound.md */
#ifndef FZGX_DOL_SASND_H
#define FZGX_DOL_SASND_H

/* The sasnd functions are in the function database's unit "?"; tools/decomp/unit_overrides.csv maps
 * them to sasnd_voice / sasnd_se / sasnd. The marker of sasnd.c's unit: */
#define UNIT_main_sasnd

#include "game.h"
#include "dolphin/arq.h"
#include "dolphin/ax.h"
#include "dolphin/axart.h"

#define SASND_BANKS 16
#define SASND_PARTS 16
#define SASND_SLOTS 16
#define SASND_CHANNELS 64
#define SASND_VOICES 64
#define SASND_QUEUE_SIZE 64

/* Fields of a message word. */
#define SASND_MSG_STATUS(m) ((u32)(m) >> 24)
#define SASND_MSG_DATA1(m) (((u32)(m) >> 16) & 0x7F)
#define SASND_MSG_DATA2(m) (((u32)(m) >> 8) & 0x7F)
#define SASND_MSG_PART(m) ((u32)(m) & 0xF)
#define SASND_MSG_ALL_PARTS 0x10u
#define SASND_MSG_NO_FORWARD 0x40u

/* Driver commands: data 1 of a message with status 0xA0 (SASND_COMMAND: the message without part and data 2,
 * as sasnd_send_command takes it). */
#define SASND_CMD_SYSTEM 0x00          /* data 2 selects: stop voices / sound effects, output mode, sequencer */
#define SASND_CMD_MASTER_LEVEL 0x01    /* SasndWork.master_level from data 2 */
#define SASND_CMD_PAUSE 0x02           /* pauses the part's list sequences and frees its song voices */
#define SASND_CMD_RESUME 0x03          /* resumes the part's list sequences */
#define SASND_CMD_MUSIC_VOLUME 0x04    /* SasndPart.music_volume from data 2 */
#define SASND_CMD_MUSIC_OFFSET 0x05    /* SasndPart.music_offset */
#define SASND_CMD_TRANSPOSE 0x07       /* part transposition of the song channels */
#define SASND_CMD_SEQ_FADE_IN 0x09     /* the part's next sequence fades in (s_seq_fade_steps[data 2]) */
#define SASND_CMD_SEQ_FADE_OUT 0x0A    /* the part's direct sequences fade out */
#define SASND_CMD_SE_VOLUME 0x10       /* SasndPart.se_volume */
#define SASND_CMD_SE_OFFSET 0x11       /* SasndPart.se_offset */
#define SASND_CMD_SONG 0x19            /* starts song data 2 of the part */
#define SASND_CMD_MUSIC_LEVEL 0x1C     /* SasndPart.music_level through the level curve */
#define SASND_CMD_CALLBACK 0x24        /* calls SasndWork.command_callback(part, data 2) */
#define SASND_CMD_SKIP_SILENT 0x28     /* channel slot data 2: no key-on while a level is 0 */
#define SASND_CMD_KEY_ALWAYS 0x29      /* channel slot data 2: key-on always */
#define SASND_CMD_MSGS_PER_UPDATE 0x30 /* SasndWork.msgs_per_update from data 2 */
#define SASND_CMD_MASTER_DB 0x31       /* master_volume = master_volume_next (0.1 dB, set by sasnd_send_command) */
#define SASND_CMD_PART_MUSIC_DB 0x34   /* part_music_volume = part_music_volume_next (0.1 dB) */
#define SASND_CMD_SE_ARRANGEMENT 0x37  /* loads the part's SE arrangement */
#define SASND_CMD_SONG_RESTART 0x38    /* starts song data 2 of the part again even if it plays */
#define SASND_CMD_PART_SE_DB 0x40      /* part_se_volume = part_se_volume_next */
#define SASND_COMMAND(cmd) (0xA0000000u | (u32)(cmd) << 16)

/* Message codes: status and data 1 of a message as one value (status << 8 | data 1), the `code` the message
 * functions take (sasnd_channel_message, sasnd_voice_message, sasnd_part_controller, sasnd_part_level_set). */
#define SASND_CODE_NOTE_OFF 0x8000
#define SASND_CODE_NOTE_ON 0x9000
#define SASND_CODE_BANK_SELECT 0xB000   /* control change 0 */
#define SASND_CODE_MODULATION 0xB001    /* control change 1 */
#define SASND_CODE_BREATH 0xB002        /* control change 2 */
#define SASND_CODE_VOLUME 0xB007        /* control change 7 */
#define SASND_CODE_PAN 0xB00A           /* control change 10 */
#define SASND_CODE_AUX_A 0xB00D         /* control change 13 */
#define SASND_CODE_AUX_B 0xB00E         /* control change 14 */
#define SASND_CODE_SUSTAIN 0xB040       /* control change 64 */
#define SASND_CODE_ALL_SOUND_OFF 0xB078 /* control change 120 */
#define SASND_CODE_PROGRAM_CHANGE 0xC000
#define SASND_CODE_PITCH_BEND 0xE000
/* driver commands (status 0xA0) */
#define SASND_CODE_MASTER_LEVEL (0xA000 | SASND_CMD_MASTER_LEVEL)
#define SASND_CODE_PAUSE (0xA000 | SASND_CMD_PAUSE)
#define SASND_CODE_MUSIC_VOLUME (0xA000 | SASND_CMD_MUSIC_VOLUME)
#define SASND_CODE_MUSIC_OFFSET (0xA000 | SASND_CMD_MUSIC_OFFSET)
#define SASND_CODE_TRANSPOSE (0xA000 | SASND_CMD_TRANSPOSE)
#define SASND_CODE_SE_VOLUME (0xA000 | SASND_CMD_SE_VOLUME)
#define SASND_CODE_SE_OFFSET (0xA000 | SASND_CMD_SE_OFFSET)
#define SASND_CODE_MUSIC_LEVEL (0xA000 | SASND_CMD_MUSIC_LEVEL)
#define SASND_CODE_PART_MUSIC_DB (0xA000 | SASND_CMD_PART_MUSIC_DB)
#define SASND_CODE_PART_SE_DB (0xA000 | SASND_CMD_PART_SE_DB)

/* Error codes passed to the error callback. */
#define SASND_ERR_FX_A_MEMORY (-1) /* info: missing heap bytes */
#define SASND_ERR_FX_B_MEMORY (-2)
#define SASND_ERR_SE_NO_BANK (-4) /* info: the message */
#define SASND_ERR_SE_INACTIVE (-5)

/* SasndBank.id of a free bank slot. */
#define SASND_BANK_FREE 0xFFFFFFFFu

/* Value of SasndVoice.state of a free voice. */
#define SASND_VOICE_FREE 0xFF
#define SASND_VOICE_MUSIC 1          /* key-on of a song channel */
#define SASND_VOICE_SE_ARRANGEMENT 2 /* key-on of a channel of the SE arrangement */
#define SASND_VOICE_SE 3             /* voice of a sound-effect slot (sasnd_se.c) */
#define SASND_VOICE_EXT 4 /* a fourth kind handled by sasnd_ext_* and the update; nothing in this game creates one */

/* SasndChannel.flags (from the channel descriptor) */
#define SASND_CH_SE 0x01            /* belongs to the SE arrangement of its part */
#define SASND_CH_FIXED_PROGRAM 0x02 /* SE levels and the bank's fixed program (TBLD +0x28) */
#define SASND_CH_ON 0x80            /* takes note-on messages */

/* SasndVoice.key_state */
#define SASND_KEY_NONE 0 /* not keyed */
#define SASND_KEY_HELD 1
#define SASND_KEY_RELEASED 2

/* SasndVoice.release_time of the voices that are not SASND_VOICE_SE: the volume envelope's phase */
#define SASND_ENV_ATTACK 0
#define SASND_ENV_DECAY 1
#define SASND_ENV_RELEASE 2

/* SasndVoice.flags */
#define SASND_VF_SUSTAINED 0x01 /* the sustain pedal holds the note */
#define SASND_VF_RELEASE 0x02   /* note-off arrived while sustained */
#define SASND_VF_NO_NOTE_OFF 0x08
#define SASND_VF_SE 0x40
#define SASND_VF_ON 0x80

/* ---- bank data (TBLD chunk, big-endian, read with read_be_*) ------------------------------- */

/* TBLD header fields (offsets of big-endian u32/u16 values from the start of the TBLD data). */
#define SASND_TBLD_SIZE_CLASS 0x00     /* u32: main-memory slot size the bank needs */
#define SASND_TBLD_ID 0x04             /* u32: bank id */
#define SASND_TBLD_CHANNELS 0x09       /* u8: channels its arrangements use */
#define SASND_TBLD_SE_ID 0x0C          /* u8 */
#define SASND_TBLD_FX_ID 0x0D          /* u8 */
#define SASND_TBLD_SONGS 0x18          /* u32 offset: song arrangements (offsets below are relative to it) */
#define SASND_TBLD_PROGRAMS 0x1C       /* u32 offset: program banks */
#define SASND_TBLD_CURVES 0x20         /* u32 offset (+4): velocity curves, 128 bytes each (SE: curve 1) */
#define SASND_TBLD_SEQUENCES 0x24      /* u32 offset: sequence table (u8 last index, then be32 id << 16 | offset) */
#define SASND_TBLD_FIXED_PROGRAM 0x28  /* u32 offset of the program of SASND_CH_FIXED_PROGRAM channels, 0 = none */
#define SASND_TBLD_SE_TABLE 0x2C       /* u32 offset: sound effects */
#define SASND_TBLD_FX_TABLE 0x30       /* u32 offset: aux effect settings */
#define SASND_TBLD_WAVES 0x38          /* u32 offset: wave table (u32 count, then SasndWaveEntry) */
#define SASND_TBLD_SONG_COUNT 0x3C     /* u16: (number of songs << 8); song offsets follow at +0x3E */
#define SASND_TBLD_SE_ARRANGEMENT 0x3E /* u16 offset (from the songs) of the SE arrangement, 0 = none */

/* SasndProgram.type */
#define SASND_PROGRAM_KEY_SPLIT 0 /* the first tone whose key_hi is >= the note */
#define SASND_PROGRAM_DRUM_MAP 1  /* one tone per note (SasndDrumMap) */
#define SASND_PROGRAM_DIRECT 2    /* tone index from the part byte and the note (any other value too) */

/* A program (pointed to by SasndChannel.program). */
typedef struct SasndProgram {
    /* 0x00 */ u8 type; /* SASND_PROGRAM_* */
    /* 0x01 */ u8 unused_01[7]; /* not used by the game */
    /* 0x08 */ u8 layer_offset[4][2]; /* be16 offsets of the layers from the program, 0 = none */
} SasndProgram;

/* One tone (sample + its playback parameters), 0x30 bytes. */
typedef struct SasndTone {
    /* 0x00 */ u8 key_hi;     /* key split: highest note of this tone */
    /* 0x01 */ u8 flags;      /* 0x80: ignores note-off */
    /* 0x02 */ u8 wave_id[2]; /* be16: 0x100.. bank waves, 1..0xFF synthetic waveforms, 0 none */
    /* 0x04 */ u8 unused_04[2]; /* not used by the game */
    /* 0x06 */ u8 pan;            /* 0x80: the channel's pan */
    /* 0x07 */ u8 span;           /* 0x80: the channel's span */
    /* 0x08 */ u8 fader;          /* index of the fader table; 0x80: the channel's */
    /* 0x09 */ u8 volume;         /* 0..255, 255 = 0 dB */
    /* 0x0A */ s8 transpose;      /* semitones */
    /* 0x0B */ s8 fine_tune;      /* 1/64 semitone */
    /* 0x0C */ u8 attack_rate[2]; /* be s16: volume envelope delta at key-on, 0 = none */
    /* 0x0E */ u8 decay_rate[2];    /* be s16: volume envelope delta once the attack is done */
    /* 0x10 */ u8 sustain_level[2]; /* be s16: volume envelope target of the decay (0.1 dB) */
    /* 0x12 */ u8 release_rate[2]; /* be s16: volume envelope delta at key-off, 0 = -96 dB at once */
    /* 0x14 */ u8 random_detune;   /* fine tune +- random(this) */
    /* 0x15 */ u8
        channel_aux;         /* non-zero (and in key-split programs): aux sends from the channel, else from the tone */
    /* 0x16 */ u8 aux_flags; /* bit 0 aux A pre-fader, bit 1 aux B pre-fader */
    /* 0x17 */ u8 aux_a;
    /* 0x18 */ u8 aux_b;
    /* 0x19 */ u8 unused_19[2]; /* not used by the game */
    /* 0x1B */ u8 exclusive_mode; /* & 0x8F: 0 none, 0x80 cut the same note, bit 0 cut / bit 1 block the
                                    group in the channel, bit 2 cut / bit 3 block it in the channel slot */
    /* 0x1C */ u8 exclusive_group;
    /* 0x1D */ u8 priority;       /* AX priority - 11 */
    /* 0x1E */ u8 pitch_lfo_wave; /* 0 sine, 1 square, 2 saw, 3 reverse saw, 4 triangle, 5 noise */
    /* 0x1F */ u8 volume_lfo_wave;
    /* 0x20 */ u8 pitch_lfo_rate[4];  /* be f32 */
    /* 0x24 */ u8 volume_lfo_rate[4]; /* be f32 */
    /* 0x28 */ u8 pitch_lfo_depth[2]; /* be u16, cents */
    /* 0x2A */ u8 volume_lfo_depth[2];
    /* 0x2C */ u8 ext_vel_curve[4]; /* byte 0: velocity curve of SASND_VOICE_EXT voices; bytes 1-3 not used */
} SasndTone; /* size = 0x30 */

/* A layer of a program: velocity range and controller sensitivities (0x20 bytes); its tones
 * (SasndTone[], program types 0 and 2) or its drum map (SasndDrumMap, type 1) follow. */
typedef struct SasndLayer {
    /* 0x00 */ u8 tone_count[2]; /* be16 */
    /* 0x02 */ u8 vel_lo;
    /* 0x03 */ u8 vel_hi;
    /* 0x04 */ u8 unused_04[2]; /* not used by the game */
    /* 0x06 */ u8 vel_curve; /* velocity curve of the bank (SASND_TBLD_CURVES) */
    /* 0x07 */ u8 unused_07[6]; /* not used by the game */
    /* 0x0D */ s8 pitch_mod_sense; /* modulation wheel -> pitch LFO depth */
    /* 0x0E */ u8 unused_0E; /* not used by the game */
    /* 0x0F */ s8 volume_mod_sense; /* modulation wheel -> volume LFO depth */
    /* 0x10 */ u8 unused_10[9]; /* not used by the game */
    /* 0x19 */ s8 bend_up; /* pitch bend range, semitones */
    /* 0x1A */ s8 bend_down;
    /* 0x1B */ u8 unused_1B[5]; /* not used by the game */
} SasndLayer; /* size = 0x20 */

/* Drum map of a type 1 layer (follows the layer header: layer + 0x20). */
typedef struct SasndDrumMap {
    /* 0x00 */ u8 key_lo;
    /* 0x01 */ u8 key_hi;
    /* 0x02 */ u8 tone_offset[][2]; /* be16 per note from key_lo, offset from the layer; 0 = none */
} SasndDrumMap;

/* The tone array after a layer header (programs of type SASND_PROGRAM_KEY_SPLIT and SASND_PROGRAM_DIRECT). */
static inline SasndTone* sasnd_layer_tones(SasndLayer* layer) { return (SasndTone*)(layer + 1); }

/* The drum map after a layer header (programs of type SASND_PROGRAM_DRUM_MAP). */
static inline SasndDrumMap* sasnd_layer_drums(SasndLayer* layer) { return (SasndDrumMap*)(layer + 1); }

/* One wave of the wave table, 0x44 bytes. */
typedef struct SasndWaveEntry {
    /* 0x00 */ u8 offset[4];     /* byte offset of the wave in the bank's PCMD data (ARAM) */
    /* 0x04 */ u8 loop_start[4]; /* AX address relative to the wave (nibbles for ADPCM) */
    /* 0x08 */ u8 end[4];
    /* 0x0C */ u8 adpcm[20][2];     /* AXPBADPCM: coefs[16], gain, pred_scale, yn1, yn2 */
    /* 0x34 */ u8 adpcm_loop[3][2]; /* AXPBADPCMLOOP */
    /* 0x3A */ u8 flags;            /* bits 0-1 format (0 PCM16, 1 PCM8, 2 ADPCM), bit 2 loop */
    /* 0x3B */ u8 stereo;           /* 1: the right channel follows the left one (offset + size) */
    /* 0x3C */ u8 rate[2];
    /* 0x3E */ u8 unused_3E[2]; /* not used by the game */
    /* 0x40 */ u8 size[4];
} SasndWaveEntry; /* size = 0x44 */

/* SasndWaveEntry.flags (also SasndWave.flags) */
#define SASND_WAVE_FORMAT 3 /* mask of the sample format: */
#define SASND_WAVE_PCM16 0
#define SASND_WAVE_PCM8 1  /* any other format value: ADPCM */
#define SASND_WAVE_LOOP 0x04

/* port: a wave entry converted to native byte order (the console code reads the big-endian entry,
 * or a synthetic one it builds on the stack, through the same pointer). */
typedef struct SasndWave {
    u32 offset;
    u32 loop_start;
    u32 end;
    u16 adpcm[20];
    u16 adpcm_loop[3];
    u8 flags;
    u8 stereo;
    u16 rate;
    u32 size;
} SasndWave;

/* Converts one big-endian wave table entry to native byte order. Used when a sound-effect track or
 * a tone starts a voice on a bank wave (wave id 0x100 and up). */
static inline void sasnd_wave_read(SasndWave* wave, const SasndWaveEntry* entry) {
    int i;
    wave->offset = read_be_u32(entry->offset);
    wave->loop_start = read_be_u32(entry->loop_start);
    wave->end = read_be_u32(entry->end);
    for (i = 0; i < 20; i++) {
        wave->adpcm[i] = read_be_u16(entry->adpcm[i]);
    }
    for (i = 0; i < 3; i++) {
        wave->adpcm_loop[i] = read_be_u16(entry->adpcm_loop[i]);
    }
    wave->flags = entry->flags;
    wave->stereo = entry->stereo;
    wave->rate = read_be_u16(entry->rate);
    wave->size = read_be_u32(entry->size);
}

/* `tbld` + the big-endian u32 offset stored at `field`. */
static inline u8* sasnd_tbld_table(u8* tbld, u32 field) { return tbld + read_be_u32(tbld + field); }

/* Entry `index` (wave id - 0x100) of a bank's wave table. */
static inline const SasndWaveEntry* sasnd_wave_entry(u8* tbld, u32 index) {
    const SasndWaveEntry* entry = (const SasndWaveEntry*)(sasnd_tbld_table(tbld, SASND_TBLD_WAVES) + 4);
    return entry + index;
}

/* PowerPC fctiwz: double -> s32 rounding toward zero, saturating (NaN -> INT_MIN); the driver
 * converts infinite levels (log10(0)) and relies on the saturation. */
static inline s32 sasnd_fctiwz(f64 x) {
    if (x != x) return (s32)0x80000000u;
    if (x >= 2147483647.0) return 0x7FFFFFFF;
    if (x <= -2147483648.0) return (s32)0x80000000u;
    return (s32)x;
}

/* ---- driver state ---------------------------------------------------------------------------- */

/* A bank slot. */
typedef struct SasndBank {
    /* 0x00 */ u32 id;           /* SASND_BANK_FREE: unused */
    /* 0x04 */ u32 aram;         /* ARAM address of the bank's PCMD data */
    /* 0x08 */ u8* tbld;         /* the bank's TBLD data (big-endian, in a main-memory slot) */
    /* 0x0C */ u8 channel_count; /* SASND_TBLD_CHANNELS */
    /* 0x0D */ u8 id_se;         /* SASND_TBLD_SE_ID: sound-effect slots select banks by it */
    /* 0x0E */ u8 id_fx;         /* SASND_TBLD_FX_ID: sasnd_fx_setup selects banks by it */
    /* 0x0F */ u8 pad_0F;
} SasndBank; /* size = 0x10 (console) */

/* A part: the song and SE arrangement playing from one bank slot. */
typedef struct SasndPart {
    /* 0x00 */ u8* song;           /* channel descriptor list of the song, NULL none */
    /* 0x04 */ u8* se_arrangement; /* channel descriptor list of the SE arrangement */
    /* 0x08 */ u8 song_no;         /* 0xFF none */
    /* 0x09 */ u8 music_level;     /* 0x7F; command 0x1C sets it from a level curve; scales the song channels */
    /* 0x0A */ u8 music_volume;    /* song channels */
    /* 0x0B */ u8 se_volume;       /* SASND_CH_FIXED_PROGRAM channels */
    /* 0x0C */ u8 music_offset;    /* added to music_volume, centred on 0x40 */
    /* 0x0D */ u8 se_offset;
    /* 0x0E */ u8 ext_level; /* 0x7F; level of the part's SASND_VOICE_EXT voices (sasnd_ext_control 0xA0120000) */
    /* 0x0F */ u8 unk_0F;    /* 0x40 (sasnd_ext_reset), never read */
} SasndPart; /* size = 0x10 (console) */

/* A MIDI channel (64, assigned to the channel slots of the parts through channel_map). */
typedef struct SasndChannel {
    /* 0x00 */ u8 used;
    /* 0x01 */ u8 flags;       /* SASND_CH_* */
    /* 0x02 */ u8 skip_silent; /* commands 0x28/0x29: no key-on while a level is 0 */
    /* 0x03 */ u8 slot;        /* channel slot 0..15 */
    /* 0x04 */ u8 bank_select; /* CC 0 */
    /* 0x05 */ u8 program_no;  /* program change */
    /* 0x06 */ u8 fader;       /* index of the fader table */
    /* 0x07 */ u8 volume;      /* CC 7 */
    /* 0x08 */ u8 pan;         /* CC 10 */
    /* 0x09 */ u8 span;
    /* 0x0A */ u8 aux_flags;      /* bit 0 aux A pre-fader, bit 1 aux B pre-fader */
    /* 0x0B */ u8 aux_a;          /* CC 13 */
    /* 0x0C */ u8 aux_b;          /* CC 14 */
    /* 0x0D */ s8 transpose_base; /* from the descriptor */
    /* 0x0E */ s8 transpose;      /* transpose_base + part transposition (command 0x07) */
    /* 0x0F */ s8 fine_tune;
    /* 0x10 */ u8 part_level; /* the part's volume + offset, 0..127 */
    /* 0x11 */ u8 pitch_bend; /* centred on 0x40 */
    /* 0x12 */ u8 sustain;    /* CC 64 */
    /* 0x13 */ u8 modulation; /* CC 1 */
    /* 0x14 */ u8 breath;     /* CC 2 */
    /* 0x15 */ u8 unk_15; /* cleared with the controllers above, never set otherwise nor read */
    /* 0x16 */ u8 pad_16[2];
    /* 0x18 */ u8* desc;    /* channel descriptor (16 bytes in the bank's arrangement) */
    /* 0x1C */ u8* program; /* SasndProgram in the bank, NULL none */
} SasndChannel;             /* size = 0x20 (console) */

/* A voice: one AX voice with its AXART articulators. */
typedef struct SasndVoice {
    /* 0x00 */ u8 state;     /* SASND_VOICE_* */
    /* 0x01 */ u8 key_state; /* SASND_KEY_* */
    /* 0x02 */ u8 channel;
    /* 0x03 */ u8 flags;           /* SASND_VF_* */
    /* 0x04 */ u8 exclusive_group; /* SasndTone.exclusive_group */
    /* 0x05 */ u8 exclusive_mode;  /* SasndTone.exclusive_mode & 0xCF */
    /* 0x06 */ u8 se_slot;         /* SE voices */
    /* 0x07 */ u8 se_track;
    /* 0x08 */ u8 priority; /* AX priority; 0x80 set: never lowered */
    /* 0x09 */ u8 pair[2];  /* the two voices of a stereo wave (0xFF none) */
    /* 0x0B */ u8 ext_part; /* SASND_VOICE_EXT voices: their part; 0xFF (sasnd_ext_reset) */
    /* 0x0C */ s16 detune;       /* random fine tune */
    /* 0x0E */ u16 release_time; /* SE voices: frames of the release; others: SASND_ENV_* */
    /* 0x10 */ s32 release_step; /* SE voices: level step per frame */
    /* 0x14 */ s32 level;        /* 0.1 dB */
    /* 0x18 */ u32 msg;          /* the note-on message */
    /* 0x1C */ SasndTone* tone;
    /* 0x20 */ SasndLayer* layer;
    /* 0x24 */ u32 serial; /* AXAcquireVoice user context */
    /* 0x28 */ u32 unk_28; /* cleared by sasnd_ext_reset and sasnd_ext_voices_stop, never read */
    /* 0x2C */ AXVPB* vpb;
    /* 0x30 */ AXART_SOUND sound;
    /* 0x44 */ u8 unused_44[0x2C]; /* not used by the game */
    /* 0x70 */ AXART_PITCH pitch;
    /* 0x7C */ AXART_VOLUME volume;
    /* 0x88 */ AXART_PANNING panning;
    /* 0x94 */ AXART_AUXA_VOLUME aux_a;
    /* 0xA0 */ AXART_AUXB_VOLUME aux_b;
    /* 0xAC */ AXART_VOLUME_ENV volume_env;
    /* 0xC0 */ AXART_PITCH_MOD pitch_mod;
    /* 0xEC */ AXART_VOLUME_MOD volume_mod;
} SasndVoice; /* size = 0x118 (console) */

#define SASND_TRACKS 16

/* SasndTrack.flags */
#define SASND_TRACK_PAUSED 0x01    /* command 0xA002 (0xA003 resumes) */
#define SASND_TRACK_FADING 0x02    /* level ramps by level_step */
#define SASND_TRACK_FADE_OUT 0x04  /* command 0xA00A */
#define SASND_TRACK_START_OFF 0x08 /* the first 0x80 list entry also posts level 0 */
#define SASND_TRACK_START_ON 0x10  /* the first 0x80 list entry also posts level 0x7F */
#define SASND_TRACK_ON 0x80

/* SasndTrack.type (first byte of the sequence) */
#define SASND_SEQ_DIRECT 0x80    /* the events follow at once (no entry list) */
#define SASND_SEQ_EXCLUSIVE 0x10 /* direct: replaces the playing sequence of the same group (low nibble) */

/* A sequencer track: plays a sequence of a bank (from the TBLD table at +0x24, selected by bits
 * 16-31 of a 0xA8..0xAC message) by posting its events as driver messages to the event queue.
 * List sequences start with a list of big-endian words (op << 24 | value): op 0x00 plays the events
 * at base + value, 0x80 posts (value << 8) | 0x80 | part, 0x90 continues the list at base + value,
 * others jump to the events at base + value with no list (value 0: stop). Events: MIDI-like status
 * (or running status), data bytes whose bit 7 means another event follows at the same time, then a
 * delta time (1 byte, or 2 with bit 7 set: 14 bits) in milliseconds at tempo 0x10000; an 0xFF byte
 * reads the next list entry. */
typedef struct SasndTrack {
    /* 0x00 */ u8 flags;       /* SASND_TRACK_*, 0: free */
    /* 0x01 */ u8 type;        /* SASND_SEQ_*, low nibble: group */
    /* 0x02 */ u8 part;        /* bank slot of the sequence, ORed into every event */
    /* 0x03 */ u8 status;      /* running status */
    /* 0x04 */ s32 tempo;      /* 16.16 per millisecond (0x10000) */
    /* 0x08 */ u32 msg;        /* the message that started it */
    /* 0x0C */ s32 time;       /* 16.16 milliseconds until the next event */
    /* 0x10 */ const u8* base; /* the sequence (list values are offsets from it) */
    /* 0x14 */ const u8* list; /* next list entry; port: NULL stands for the console's 0xFF000000 (no list) */
    /* 0x18 */ const u8* pos;  /* next event */
    /* 0x1C */ s32 level;      /* 16.16, 0..0x7F0000 */
    /* 0x20 */ s32 level_prev; /* last level posted */
    /* 0x24 */ s32 level_step; /* per update while SASND_TRACK_FADING */
} SasndTrack;                  /* size = 0x28 (console) */

/* Callback of driver command 0x24 (part, value). */
typedef void (*SasndCommandCallback)(s32 part, s32 value);
/* Error callback (SASND_ERR_*, info). */
typedef void (*SasndErrorCallback)(s32 error, u32 info);

/* SasndWork.output_mode */
#define SASND_OUTPUT_MONO 0
#define SASND_OUTPUT_STEREO 1
#define SASND_OUTPUT_SURROUND 2
#define SASND_OUTPUT_DPL2 3 /* Dolby Pro Logic II */

/* SasndWork.fx_type: the aux effect of a bus */
#define SASND_FX_REVERB_STD 0
#define SASND_FX_REVERB_HI 1
#define SASND_FX_CHORUS 2
#define SASND_FX_DELAY 3
#define SASND_FX_NONE 0xFF

/* The driver's main state (main.dol s_sasnd_work, reached through g_sasnd_work); the sound-effect slots, the aux
 * effect state and the ARAM requests are file statics of sasnd_se.c and sasnd.c. */
typedef struct SasndWork {
    /* 0x0000 */ SasndBank banks[SASND_BANKS];
    /* 0x0100 */ u8* main_area; /* main memory for the TBLD slots */
    /* 0x0104 */ u8* main_slot_base[16];
    /* 0x0144 */ u32 main_slot_size[16];
    /* 0x0184 */ u8 main_slot_used[16];
    /* 0x0194 */ u32 main_area_size;
    /* 0x0198 */ u8* main_free; /* main memory after the slots (loader bounce buffer) */
    /* 0x019C */ u32 main_free_size;
    /* 0x01A0 */ u32 aram_area;    /* ARAM for the driver */
    /* 0x01A4 */ u32 aram_silence; /* 0x100 zero bytes: loop target of one-shot waves */
    /* 0x01A8 */ u32 aram_synth;   /* synthetic waveforms (wave ids < 0x100) */
    /* 0x01AC */ u32 aram_slot_base[16];
    /* 0x01EC */ u32 aram_slot_size[16];
    /* 0x022C */ u8 aram_slot_used[16];
    /* 0x023C */ u32 aram_area_size;
    /* 0x0240 */ u32 msg_queue[SASND_QUEUE_SIZE]; /* messages from the game (sasnd_queue_put) */
    /* 0x0340 */ u32 event_queue[SASND_QUEUE_SIZE];
    /* 0x0440 */ u8 event_count;
    /* 0x0441 */ u8 msg_count;
    /* 0x0442 */ u8 event_read;
    /* 0x0443 */ u8 msg_write;
    /* 0x0444 */ u32 msg; /* the message being executed */
    /* 0x0448 */ u32 seq_fade_step; /* command 0xA009: the next sequence of seq_fade_part fades in
                                       (sasnd_seq_command) */
    /* 0x044C */ u32 voice_serial;
    /* 0x0450 */ u32 update_ms;       /* milliseconds since the previous sasnd_update */
    /* 0x0454 */ u32 external_memory; /* sasnd_init: the caller gave the main memory / ARAM areas */
    /* 0x0458 */ u8 seq_fade_part;
    /* 0x0459 */ u8 event_write;
    /* 0x045A */ u8 msg_read;
    /* 0x045B */ u8 cur_part; /* part of the channel being keyed on */
    /* 0x045C */ u8 unused_45C; /* not used by the game */
    /* 0x045D */ u8 update_ready; /* 1 while no sasnd_update runs */
    /* 0x045E */ u8 msgs_per_update; /* game messages sasnd_update moves to the event queue (0x40; command 0x30) */
    /* 0x045F */ u8 slots_ready;   /* sasnd_set_slot_sizes done */
    /* 0x0460 */ u8 channels_used; /* sum of the loaded banks' channel_count (<= 64) */
    /* 0x0461 */ u8 master_level;  /* command 0x01, 0..127 */
    /* 0x0462 */ u8 stereo;        /* 0: mono output, pans folded into the level */
    /* 0x0463 */ u8 output_mode;   /* SASND_OUTPUT_* */
    /* 0x0464 */ s8 msg_lock;
    /* 0x0465 */ u8 unk_465; /* cleared by sasnd_reset, never read */
    /* 0x0466 */ u8 pad_466[2];
    /* 0x0468 */ u32 update_count;
    /* 0x046C */ u32 rejected_msg; /* last note-on above the pitch limit */
    /* 0x0470 */ u8 fx_type[2];    /* aux A / B effect: SASND_FX_* */
    /* 0x0472 */ u8 fx_bank;
    /* 0x0473 */ u8 fx_index;
    /* 0x0474 */ u8 fx_bank_request; /* command 0xA4 0x70 */
    /* 0x0475 */ u8 pad_475[3];
    /* 0x0478 */ u32 unk_478; /* TBLD +0x10 of the last bank loaded (0 in this game's banks), never read */
    /* 0x047C */ u32 unk_47C; /* TBLD +0x14 of the last bank loaded (0 in this game's banks), never read */
    /* 0x0480 */ u8 unused_480[8]; /* not used by the game */
    /* 0x0488 */ SasndPart parts[SASND_PARTS];
    /* 0x0588 */ SasndChannel channels[SASND_CHANNELS];
    /* 0x0D88 */ u8 channel_map[SASND_PARTS][SASND_SLOTS][4]; /* channels of each part's slots, 0xFF none */
    /* 0x1188 */ SasndTrack tracks[SASND_TRACKS];             /* the sequencer (sasnd_seq_*) */
    /* 0x1408 */ SasndVoice voices[SASND_VOICES];
    /* 0x5A08 */ u8 ext_level; /* 0x7F; level of all SASND_VOICE_EXT voices */
    /* 0x5A09 */ u8 pad_5A09[3];
    /* 0x5A0C */ u32 unk_5A0C; /* 1 (sasnd_ext_reset), never read */
    /* 0x5A10 */ s16 master_volume;      /* 0.1 dB */
    /* 0x5A12 */ s16 master_volume_next; /* copied to master_volume by command 0x31 */
    /* 0x5A14 */ s16 ext_part_volume[16]; /* 0.1 dB, SASND_VOICE_EXT voices of each part (sasnd_ext_control
                                             0xA0220000) */
    /* 0x5A34 */ s16 part_music_volume[16]; /* 0.1 dB */
    /* 0x5A54 */ s16 part_se_volume[16];
    /* 0x5A74 */ s16 se_slot_volume[16];
    /* 0x5A94 */ s16 unk_5A94[16]; /* cleared by sasnd_reset, never read */
    /* 0x5AB4 */ s16 part_music_volume_next[16]; /* copied by command 0x34 */
    /* 0x5AD4 */ s16 part_se_volume_next[16];    /* copied by command 0x40 */
    /* 0x5AF4 */ s16 se_slot_volume_next[16];    /* copied by SASND_SE_CMD_SLOT_DB */
    /* 0x5B14 */ u32 last_tick; /* OSGetTick of the previous sasnd_update */
    /* 0x5B18 */ SasndCommandCallback command_callback;
    /* 0x5B1C */ SasndErrorCallback error_callback;
    /* 0x5B20 */ s32 fx_heap; /* heap of the aux effects, HEAP_NONE: g_main_heap */
} SasndWork;

/* g_sasnd_work (.sbss g_sasnd_work): the driver state, set by the init function. */
extern SasndWork* g_sasnd_work;

/* ---- sasnd.c functions ------------------------------------------------------------------------ */

void sasnd_fx_setup(u8 bank_id, u8 fx_index);
s32 sasnd_pitch_bend(u8 channel, s8 range_up, s8 range_down);
void sasnd_part_controller(u16 code, u8 part);
void sasnd_controller_all_parts(u16 code);
void sasnd_controller_message_parts(u16 code);
void sasnd_part_level_set(u16 code, u16 kind);
void sasnd_channel_message(u16 code);
void sasnd_voice_message_parts(u16 code);
s32 sasnd_voice_alloc(u8 priority);
void sasnd_voice_message(u16 code, u32 mask);
void sasnd_part_reset_channels(u8 part, u8 se);
void sasnd_channel_set_program(u8 part, u8 channel);
void sasnd_part_setup_channels(u8 part, u8* arrangement);
void sasnd_part_load_se_arrangement(void);
void sasnd_part_load_song(u8 force);
void sasnd_part_init(u8 part);
void sasnd_set_fx_heap(s32 heap);
void sasnd_set_error_callback(SasndErrorCallback callback);
void sasnd_set_command_callback(SasndCommandCallback callback);
s32 sasnd_fx_request(s32 command, u32 value);
void sasnd_event_post(u32 event);
void sasnd_arq_done(ARQRequest* request);
void sasnd_arq_done_free(ARQRequest* request);
s32 sasnd_set_slot_sizes(const u8* sizes);
s32 sasnd_bank_unload(u32 slot);
s32 sasnd_bank_load_file(const char* path, u32 slot);
s32 sasnd_bank_load(const u8* pack, u32 slot);
s32 sasnd_get_part_volume(u32 part, s32 command);
s32 sasnd_send_control(u32 part, u32 channel, s32 command, s32 value);
s32 sasnd_send_command(u32 part, s32 command, s32 value);
s32 sasnd_queue_put(u32 msg);
void sasnd_update(void);
s32 sasnd_quit(void);
s32 sasnd_init(u32 external, u32 main_size, u32 aram_size, u8* main_area, u32 aram_area);
void sasnd_seq_update(void);
void sasnd_seq_stop(u32 msg);
void sasnd_seq_command(u32 msg);
void sasnd_seq_message(void);
s32 sasnd_ext_control(u32 part, s32 command, s32 value);

/* g_sasnd_synth_waves: the synthesized waveforms sasnd_init copies to ARAM (aram_synth), the waves of
 * the tone and sound-effect wave ids 1..0xFF: 42 single cycles of 100 big-endian PCM16 samples
 * (0x20D0 bytes; wave 1 is a sine), always looped; ids 1..42 play cycle id - 1 (100 samples), ids
 * 43..84 two neighbouring cycles from cycle id - 43 (200 samples), ids 85.. the 50 samples at
 * (id - 85) * 100 bytes (sasnd_key_on, sasnd_se.c). The copy is SASND_SYNTH_WAVES_SIZE bytes, so it
 * also takes the 16 bytes after the waves (0x80094E10: the words 1, 2, 0, 0). port: on the console
 * they are part of main.dol (.rodata 0x80092D40; the pointer is .sdata2 0x801A7348). They are the
 * disc's, never part of the program: the application reads them from the user's sys/main.dol and
 * points this at those bytes before game_main (src/app/dol_assets.cpp, checked by their SHA-1); until
 * then, and when main.dol is missing or another release's, it points at silence. No sound of F-Zero GX
 * plays them (docs/AUDIO.md "sasnd"), so they are never heard either way. */
#define SASND_SYNTH_WAVES_SIZE 0x20E0
extern const void* g_sasnd_synth_waves;

#endif
