/* sasnd_voice.c - the voices of the sasnd driver (main.dol 0x8005C298-0x800605FF; the original file name is not
 * known): key-on of the MIDI channels' tones (sasnd_key_on), the levels, pans, pitch and aux sends of playing voices
 * (sasnd_voice_update_*), voice release and free, and the message dispatcher sasnd_execute_message that runs every
 * driver message. Structures in sasnd.h; more in docs/AUDIO.md. */
/* Subsystem document: docs/game/sound.md */
/* clang-format off */
#include "game.h"
#include "dol/sasnd_voice.h"
#include "dol/msl_math.h"
#include "dol/msl_stdlib.h"
#include "dol/sasnd.h"
#include "dol/sasnd_se.h"
#include "dolphin/mix.h"
/* clang-format on */

/* Values of the fader table, 0.1 dB (main.dol 0x800929D8). */
static const s16 s_fader_table[16] = {
    -900, -420, -390, -360, -330, -300, -270, -240, -210, -180, -150, -120, -90, -60, -30, 0,
};

/* The level tables that follow the fader table in .rodata (0x800929F8..0x80092B37). They are kept in
 * one object in console order: pan positions below 4 give the table index 255 and read on into the
 * following tables (sasnd_pan_levels), fader indices above 15 read them as s16 (sasnd_fader_get). */
static const struct {
    u8 left[32];   /* 0x800929F8: left channel level of a stereo wave per pan / 4 (255 = 0 dB) */
    u8 right[32];  /* 0x80092A18 */
    u8 curve[128]; /* 0x80092A38: MIDI pan / span value -> AX pan / span */
    u8 level[128]; /* 0x80092AB8: command 0x1C value -> SasndPart.music_level */
} s_tables = {
    {
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xEF, 0xDF, 0xCF, 0xBF, 0xAF, 0x9F, 0x8F, 0x7F, 0x6F, 0x5F, 0x4F, 0x3F, 0x2F, 0x1F, 0x0F, 0x00,
    },
    {
        0x0F, 0x1F, 0x2F, 0x3F, 0x4F, 0x5F, 0x6F, 0x7F, 0x8F, 0x9F, 0xAF, 0xBF, 0xCF, 0xDF, 0xEF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,
    },
    {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03, 0x04, 0x04, 0x05, 0x05, 0x06, 0x07, 0x07, 0x08, 0x09,
        0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x13, 0x14, 0x15, 0x17, 0x18, 0x1A, 0x1C, 0x1D,
        0x1F, 0x21, 0x23, 0x25, 0x27, 0x29, 0x2B, 0x2E, 0x30, 0x32, 0x34, 0x36, 0x38, 0x3A, 0x3C, 0x3E,
        0x40, 0x42, 0x44, 0x46, 0x48, 0x4A, 0x4C, 0x4E, 0x50, 0x52, 0x54, 0x57, 0x59, 0x5B, 0x5D, 0x5E,
        0x60, 0x62, 0x64, 0x65, 0x67, 0x68, 0x6A, 0x6B, 0x6C, 0x6E, 0x6F, 0x70, 0x71, 0x72, 0x73, 0x74,
        0x75, 0x76, 0x77, 0x77, 0x78, 0x79, 0x79, 0x7A, 0x7B, 0x7B, 0x7C, 0x7C, 0x7C, 0x7D, 0x7D, 0x7D,
        0x7E, 0x7E, 0x7E, 0x7E, 0x7E, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
    },
    {
        0x00, 0x0B, 0x0F, 0x13, 0x16, 0x19, 0x1B, 0x1D, 0x1F, 0x21, 0x23, 0x25, 0x27, 0x28, 0x2A, 0x2B,
        0x2D, 0x2E, 0x2F, 0x31, 0x32, 0x33, 0x34, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E,
        0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x49, 0x4A, 0x4B, 0x4C, 0x4D,
        0x4E, 0x4E, 0x4F, 0x50, 0x51, 0x52, 0x52, 0x53, 0x54, 0x55, 0x55, 0x56, 0x57, 0x58, 0x58, 0x59,
        0x5A, 0x5A, 0x5B, 0x5C, 0x5C, 0x5D, 0x5E, 0x5E, 0x5F, 0x60, 0x60, 0x61, 0x62, 0x62, 0x63, 0x64,
        0x64, 0x65, 0x66, 0x66, 0x67, 0x67, 0x68, 0x69, 0x69, 0x6A, 0x6A, 0x6B, 0x6C, 0x6C, 0x6D, 0x6D,
        0x6E, 0x6E, 0x6F, 0x70, 0x70, 0x71, 0x71, 0x72, 0x72, 0x73, 0x74, 0x74, 0x75, 0x75, 0x76, 0x76,
        0x77, 0x77, 0x78, 0x78, 0x79, 0x79, 0x7A, 0x7A, 0x7B, 0x7B, 0x7C, 0x7C, 0x7D, 0x7D, 0x7E, 0x7F,
    },
};

/* `x` << 16 as a 16.16 value (the AXART articulators' units). */
#define SASND_FIX16(x) ((s32)((u32)(s32)(x) << 16))

/* Fader table entry `index` (0.1 dB). port: indices past the 16 entries read the following tables as
 * big-endian s16, like the console's lhax. */
static s16 sasnd_fader_get(u32 index) {
    if (index < 16) {
        return s_fader_table[index];
    }
    return read_be_s16((const u8*)&s_tables + (index - 16) * 2);
}

/* AXART LFO of a tone: `wave` selects the AXART waveform, `rate` the samples per AX frame. */
static void sasnd_lfo_init(AXART_LFO* lfo, u8 wave, f32 rate) {
    if (wave == 0) {
        AXARTInitLfo(lfo, AXARTSine, AXART_SINE_SAMPLES, rate);
    } else if (wave == 1) {
        AXARTInitLfo(lfo, AXARTSquare, AXART_SQUARE_SAMPLES, rate);
    } else if (wave == 2) {
        AXARTInitLfo(lfo, AXARTSaw, AXART_SAW_SAMPLES, rate);
    } else if (wave == 3) {
        AXARTInitLfo(lfo, AXARTReverseSaw, AXART_REVSAW_SAMPLES, rate);
    } else if (wave == 4) {
        AXARTInitLfo(lfo, AXARTTriangle, AXART_TRIANGLE_SAMPLES, rate);
    } else if (wave == 5) {
        AXARTInitLfo(lfo, AXARTNoise, AXART_NOISE_SAMPLES, rate);
    }
}

/* Initialises the eight articulators of a voice (the original inlines this per voice). */
static void sasnd_voice_init_articulators(SasndVoice* voice) {
    AXARTInitArtPanning(&voice->panning);
    AXARTInitArtPitch(&voice->pitch);
    AXARTInitArtVolume(&voice->volume);
    AXARTInitArtAuxAVolume(&voice->aux_a);
    AXARTInitArtAuxBVolume(&voice->aux_b);
    AXARTInitArtVolumeEnv(&voice->volume_env);
    AXARTInitArtPitchMod(&voice->pitch_mod);
    AXARTInitArtVolumeMod(&voice->volume_mod);
}

/* Adds the articulators to the voice's sound in the original order and starts articulating it. */
static void sasnd_voice_add_articulators(SasndVoice* voice) {
    AXARTAddArticulator(&voice->sound, &voice->pitch.art);
    AXARTAddArticulator(&voice->sound, &voice->volume.art);
    AXARTAddArticulator(&voice->sound, &voice->aux_a.art);
    AXARTAddArticulator(&voice->sound, &voice->aux_b.art);
    AXARTAddArticulator(&voice->sound, &voice->volume_env.art);
    AXARTAddArticulator(&voice->sound, &voice->panning.art);
    AXARTAddArticulator(&voice->sound, &voice->pitch_mod.art);
    AXARTAddArticulator(&voice->sound, &voice->volume_mod.art);
    AXARTAddSound(&voice->sound);
}

/* Lowers the AX priority of a voice that just started by one (priorities with bit 7 stay). */
static void sasnd_voice_lower_priority(SasndVoice* voice) {
    if (voice->priority >= 2 && !(voice->priority & 0x80)) {
        voice->priority = voice->priority - 1;
        AXSetVoicePriority(voice->vpb, voice->priority);
    }
}

/* LFO depth of a voice: the tone's depth plus the modulation wheel scaled by the layer's sensitivity
 * (`max`: 1200 cents for the pitch LFO, 120 (12 dB) for the volume LFO). */
static s32 sasnd_mod_depth(s8 sense, u8 modulation, u32 base, s32 max) {
    s32 depth;

    if (sense > 0) {
        depth = (((((s32)sense + 1) * max) >> 7) * modulation >> 7) + (s32)base;
        if (depth > max) {
            depth = max;
        }
    } else if (sense < 0) {
        s32 amount = sasnd_fctiwz(fabs((f64)sense));
        depth = (s32)base - (((amount * max) >> 7) * modulation >> 7);
        if (depth < 0) {
            depth = 0;
        }
    } else {
        depth = (s32)base;
    }
    return depth;
}

/* Aux send level (0.1 dB) of a send value 0..127; -90.4 dB for 0. */
static s32 sasnd_aux_level(u8 value) {
    if (value != 0) {
        return sasnd_fctiwz(10.0 * (20.0 * msl_log10((f32)value / 127.0f)));
    }
    return -904;
}

/* The body of sasnd_pan_levels (main 0x8005DB68), which the original also has inline in
 * sasnd_voice_update_pan, sasnd_voice_update_level and sasnd_key_on. */
static inline void sasnd_pan_levels_body(s16 pan, s16 base, s16* out_left, s16* out_right, f32 level_db) {
    /* port: index 255 (pan < 4) reads past the 32-entry tables, see s_tables */
    u8 index = (u8)(pan / 4 - 1);
    f32 left = level_db + (f32)(20.0 * msl_log10((f32)((const u8*)&s_tables)[index] / 255.0f));
    f32 right = level_db + (f32)(20.0 * msl_log10((f32)((const u8*)&s_tables)[32 + index] / 255.0f));

    *out_left = (s16)sasnd_fctiwz(ppc_fmadds(10.0f, left, (f32)base));
    *out_right = (s16)sasnd_fctiwz(ppc_fmadds(10.0f, right, (f32)base));
    if (*out_left < -960) {
        *out_left = -960;
    }
    if (*out_right < -960) {
        *out_right = -960;
    }
}

/* Modulation wheel change (`controller` 1; the breath controller, 2, changes nothing): new LFO
 * depths of a voice. */
/* @orig main 0x8005C298 */
void sasnd_voice_update_modulation(u32 voice, u8 controller) {
    SasndWork* work = g_sasnd_work;
    SasndVoice* v = &work->voices[voice];
    SasndLayer* layer;
    SasndTone* tone;
    s32 depth;

    if (work->channels[v->channel].program == NULL) {
        return;
    }
    layer = v->layer;
    tone = v->tone;
    if (controller != 1) {
        return;
    }
    depth = sasnd_mod_depth(layer->pitch_mod_sense, work->channels[v->channel].modulation,
                            read_be_u16(tone->pitch_lfo_depth), 1200);
    g_sasnd_work->voices[voice].pitch_mod.cents = SASND_FIX16(depth);
    v = &g_sasnd_work->voices[voice];
    depth = sasnd_mod_depth(layer->volume_mod_sense, g_sasnd_work->channels[v->channel].modulation,
                            read_be_u16(tone->volume_lfo_depth), 120);
    v->volume_mod.attenuation = SASND_FIX16(depth);
    v->volume.attenuation = SASND_FIX16(v->level - depth);
}

/* New pitch of a voice (pitch bend, transposition, fine tune; the random detune of the key-on
 * stays). */
/* @orig main 0x8005C478 */
void sasnd_voice_update_pitch(u32 voice) {
    SasndWork* work = g_sasnd_work;
    SasndVoice* v = &work->voices[voice];
    u8 channel = v->channel;
    SasndChannel* ch = &work->channels[channel];
    SasndProgram* program = (SasndProgram*)ch->program;
    SasndTone* tone;
    SasndLayer* layer;
    u32 note;
    s32 semitones;
    s32 fine;
    s32 bend;

    if (program == NULL) {
        return;
    }
    tone = v->tone;
    note = (v->msg >> 16) & 0xFF;
    semitones =
        (s32)tone->transpose + ((s32)ch->transpose + (program->type != SASND_PROGRAM_KEY_SPLIT ? 0 : (s32)note - 60));
    fine = (s32)tone->fine_tune + (s32)ch->fine_tune;
    layer = v->layer;
    if (tone->random_detune != 0) {
        fine += v->detune;
    } else {
        v->detune = 0;
    }
    bend = sasnd_pitch_bend(channel, layer->bend_up, layer->bend_down);
    fine += (bend >> 2) & 0x3F;
    semitones += bend >> 8;
    g_sasnd_work->voices[voice].pitch.cents =
        SASND_FIX16(sasnd_fctiwz(ppc_fmadd(100.0, (f64)semitones, 1.5625 * (f64)fine)));
}

/* New aux send levels of a voice. */
/* @orig main 0x8005C5C8 */
void sasnd_voice_update_aux(u32 voice) {
    SasndWork* work = g_sasnd_work;
    SasndVoice* v = &work->voices[voice];
    u8 channel = v->channel;
    SasndProgram* program = (SasndProgram*)work->channels[channel].program;
    SasndTone* tone;
    s32 aux_a;
    s32 aux_b;

    if (program == NULL) {
        return;
    }
    tone = v->tone;
    if (tone->channel_aux != 0 || program->type == SASND_PROGRAM_KEY_SPLIT) {
        aux_a = sasnd_aux_level(work->channels[channel].aux_a);
        aux_b = sasnd_aux_level(g_sasnd_work->channels[channel].aux_b);
    } else {
        aux_a = sasnd_aux_level(tone->aux_a);
        aux_b = sasnd_aux_level(tone->aux_b);
    }
    g_sasnd_work->voices[voice].aux_a.attenuation = aux_a;
    g_sasnd_work->voices[voice].aux_b.attenuation = aux_b;
}

/* New pan of a voice; the two voices of a stereo wave get new levels instead. */
/* @orig main 0x8005C7C0 */
void sasnd_voice_update_pan(u32 voice) {
    SasndVoice* v = &g_sasnd_work->voices[voice];
    SasndTone* tone = v->tone;
    f32 level_db;
    s16 base;
    s16 left;
    s16 right;
    s16 level;
    u8 p;
    u8 pan;

    sasnd_tone_level(v->layer, tone, v->channel, (u8)((v->msg >> 8) & 0xFF), &level_db, &base);
    v = &g_sasnd_work->voices[voice];
    p = tone->pan;
    if (p & 0x80) {
        p = g_sasnd_work->channels[v->channel].pan;
    }
    pan = s_tables.curve[p];
    if (v->pair[0] != 0xFF || v->pair[1] != 0xFF) {
        sasnd_pan_levels_body(pan, base, &left, &right, level_db);
        level = right;
        if (g_sasnd_work->voices[voice].pair[0] == voice) {
            level = left;
        }
        v = &g_sasnd_work->voices[voice];
        v->volume.attenuation = SASND_FIX16(level - (v->volume_mod.attenuation >> 16));
        g_sasnd_work->voices[voice].level = level;
    } else {
        v->panning.pan = pan;
    }
}

/* New level of a voice (velocity, volumes, pan of a stereo pair). */
/* @orig main 0x8005C9D8 */
void sasnd_voice_update_level(u32 voice) {
    SasndVoice* v = &g_sasnd_work->voices[voice];
    SasndTone* tone = v->tone;
    f32 level_db;
    s16 base;
    s16 left;
    s16 right;
    s16 level;
    u8 p;

    level = sasnd_tone_level(v->layer, tone, v->channel, (u8)((v->msg >> 8) & 0xFF), &level_db, &base);
    v = &g_sasnd_work->voices[voice];
    if (v->pair[0] != 0xFF || v->pair[1] != 0xFF) {
        p = tone->pan;
        if (p & 0x80) {
            p = g_sasnd_work->channels[v->channel].pan;
        }
        sasnd_pan_levels_body(s_tables.curve[p], base, &left, &right, level_db);
        if (g_sasnd_work->voices[voice].pair[0] == voice) {
            level = left;
        } else {
            level = right;
        }
    }
    v = &g_sasnd_work->voices[voice];
    v->volume.attenuation = SASND_FIX16(level - (v->volume_mod.attenuation >> 16));
    g_sasnd_work->voices[voice].level = level;
}

/* Driver commands 0xA0000x00 (data 2 = x of the 0xA0 command 0): stop voices at once -
 * 0x01 all (but priority-locked ones), 0x02 song voices, 0x03 SE-arrangement voices; 0x11-0x13 the
 * same for the message's part only. 0x01/0x11 also reset the controllers. */
/* @orig main 0x8005CBF4 */
void sasnd_voices_stop(u32 command) {
    u32 sub = command + 0x60000000;
    u32 part = g_sasnd_work->msg & 0x1F;
    u32 i;

    for (i = 0; (u8)i < SASND_VOICES; i++) {
        SasndVoice* v = &g_sasnd_work->voices[(u8)i];
        if (sub == 0x100) {
            if (!(v->priority & 0x80) && v->state != SASND_VOICE_FREE) {
                sasnd_voice_free((u8)i);
            }
        } else if (sub == 0x200) {
            if (v->state == SASND_VOICE_MUSIC) {
                sasnd_voice_free((u8)i);
            }
        } else if (sub == 0x300) {
            if (v->state == SASND_VOICE_SE_ARRANGEMENT && !(v->priority & 0x80)) {
                sasnd_voice_free((u8)i);
            }
        } else if (sub == 0x1100) {
            if ((v->msg & 0xF) == part && !(v->priority & 0x80) && v->state != SASND_VOICE_FREE) {
                sasnd_voice_free((u8)i);
            }
        } else if (sub == 0x1200) {
            if (v->state == SASND_VOICE_MUSIC && (v->msg & 0xF) == part) {
                sasnd_voice_free((u8)i);
            }
        } else if (sub == 0x1300) {
            if (v->state == SASND_VOICE_SE_ARRANGEMENT && (v->msg & 0xF) == part && !(v->priority & 0x80)) {
                sasnd_voice_free((u8)i);
            }
        }
    }
    if (sub == 0x100) {
        sasnd_controller_all_parts(1);
    } else if (sub == 0x1100) {
        sasnd_part_controller(0x11, (u8)part);
    }
    if (!(g_sasnd_work->msg & SASND_MSG_NO_FORWARD)) {
        sasnd_seq_command(g_sasnd_work->msg);
    }
}

/* Level of a key-on (0.1 dB, at least -96 dB): the velocity through the layer's velocity curve, the
 * tone volume, the channel volume and part level, the part and master levels in dB
 * (*out_level_db), on the part's base level (*out_base). */
/* @orig main 0x8005D258 */
s16 sasnd_tone_level(SasndLayer* layer, SasndTone* tone, u8 channel, u8 velocity, f32* out_level_db, s16* out_base) {
    SasndWork* work = g_sasnd_work;
    u8* tbld = work->banks[work->cur_part].tbld;
    u8* curve;
    f32 db;
    f32 total;
    s32 level;
    u32 i;

    /* No bank table for the current part: -96 dB. */
    if (tbld == NULL) {
        *out_level_db = -960.0f;
        *out_base = -960;
        return -960;
    }
    /* The layer's 128-byte velocity curve in the bank table, read at the velocity. */
    curve = sasnd_tbld_table(tbld, SASND_TBLD_CURVES) + 4 + layer->vel_curve * 128;
    for (i = 0; (u8)i < velocity; i++) {
        curve++;
    }
    /* Each factor adds 20 log10 of its share of full scale (curve and tone volume 255, the 7-bit
     * levels 127); a zero factor sets -960 dB (silence). */
    if (*curve != 0) {
        db = (f32)(20.0 * msl_log10((f32)*curve / 255.0f));
    } else {
        db = -960.0f;
    }
    if (tone->volume != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)tone->volume / 255.0f));
    } else {
        db = -960.0f;
    }
    if (g_sasnd_work->channels[channel].volume != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)g_sasnd_work->channels[channel].volume / 127.0f));
    } else {
        db = -960.0f;
    }
    if (g_sasnd_work->channels[channel].part_level != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)g_sasnd_work->channels[channel].part_level / 127.0f));
    } else {
        db = -960.0f;
    }
    /* SE-arrangement channels (SASND_CH_SE) take the part's SE volume as the base; song channels add
     * the part's music level and take its music volume. */
    work = g_sasnd_work;
    if (work->channels[channel].flags & SASND_CH_SE) {
        level = work->part_se_volume[work->cur_part];
    } else {
        u8 part_level = work->parts[work->cur_part].music_level;
        if (part_level != 0) {
            db = db + (f32)(20.0 * msl_log10((f32)part_level / 127.0f));
        } else {
            db = -960.0f;
        }
        level = g_sasnd_work->part_music_volume[g_sasnd_work->cur_part];
    }
    if (g_sasnd_work->master_level != 0) {
        total = db + (f32)(20.0 * msl_log10((f32)g_sasnd_work->master_level / 127.0f));
    } else {
        total = -960.0f;
    }
    *out_level_db = total;
    level = level + g_sasnd_work->master_volume;
    *out_base = (s16)level;
    /* Result in 0.1 dB: the base (part volume + master volume, *out_base) plus the dB total,
     * at least -96 dB. */
    level = level + sasnd_fctiwz(10.0f * total);
    if ((s16)level < -960) {
        level = -960;
    }
    return (s16)level;
}

/* Exclusive groups of a tone about to be keyed on (SasndTone.exclusive_mode): releases the voices
 * it cuts off; returns 1 when a voice of its group blocks the key-on. */
/* @orig main 0x8005D5A4 */
s32 sasnd_exclusive_check(SasndTone* tone) {
    SasndWork* work;
    u32 mode = tone->exclusive_mode & 0x8F;
    u32 i;

    if (mode == 0) {
        return 0;
    }
    if (mode == 0x80) {
        /* the same note in the same channel slot and part */
        for (i = 0; i < SASND_VOICES; i++) {
            SasndVoice* v;
            work = g_sasnd_work;
            v = &work->voices[i];
            if ((v->state == SASND_VOICE_MUSIC || v->state == SASND_VOICE_SE_ARRANGEMENT) &&
                v->exclusive_mode == 0x80 && (v->msg & 0x0F7F00FF) == (work->msg & 0x0F7F00FF) &&
                v->state != SASND_VOICE_FREE) {
                sasnd_voice_release(i);
            }
        }
        return 0;
    }
    if (mode & 1) {
        /* the group in the same channel slot and part */
        for (i = 0; i < SASND_VOICES; i++) {
            SasndVoice* v;
            work = g_sasnd_work;
            v = &work->voices[i];
            if ((v->state == SASND_VOICE_MUSIC || v->state == SASND_VOICE_SE_ARRANGEMENT) &&
                v->exclusive_mode == 0x81 && (v->msg & 0x0F00000F) == (work->msg & 0x0F00000F) &&
                v->exclusive_group == tone->exclusive_group && v->state != SASND_VOICE_FREE) {
                sasnd_voice_release(i);
            }
        }
        return 0;
    }
    if (mode & 2) {
        work = g_sasnd_work;
        for (i = 0; i < SASND_VOICES; i++) {
            SasndVoice* v = &work->voices[i];
            if ((v->state == SASND_VOICE_MUSIC || v->state == SASND_VOICE_SE_ARRANGEMENT) &&
                v->exclusive_mode == 0x82 && (v->msg & 0x0F00000F) == (work->msg & 0x0F00000F) &&
                v->exclusive_group == tone->exclusive_group) {
                return 1;
            }
        }
        return 0;
    }
    if (mode & 4) {
        /* the group in the same channel slot of any part */
        for (i = 0; i < SASND_VOICES; i++) {
            SasndVoice* v;
            work = g_sasnd_work;
            v = &work->voices[i];
            if ((v->state == SASND_VOICE_MUSIC || v->state == SASND_VOICE_SE_ARRANGEMENT) &&
                v->exclusive_mode == 0x84 && (v->msg & 0x0F000000) == (work->msg & 0x0F000000) &&
                v->exclusive_group == tone->exclusive_group && v->state != SASND_VOICE_FREE) {
                sasnd_voice_release(i);
            }
        }
        return 0;
    }
    if (mode & 8) {
        work = g_sasnd_work;
        for (i = 0; i < SASND_VOICES; i++) {
            SasndVoice* v = &work->voices[i];
            if ((v->state == SASND_VOICE_MUSIC || v->state == SASND_VOICE_SE_ARRANGEMENT) &&
                v->exclusive_mode == 0x88 && (v->msg & 0x0F000000) == (work->msg & 0x0F000000) &&
                v->exclusive_group == tone->exclusive_group) {
                return 1;
            }
        }
    }
    return 0;
}

/* Levels (0.1 dB) of the left and right voice of a stereo wave at AX pan position `pan`:
 * `base` + 10 * (`level_db` + the pan tables' attenuation), at least -96 dB. */
/* @orig main 0x8005DB68 */
void sasnd_pan_levels(s16 pan, s16 base, s16* out_left, s16* out_right, f32 level_db) {
    sasnd_pan_levels_body(pan, base, out_left, out_right, level_db);
}

/* Note-on of one layer of the channel's program: finds the tone for the note and velocity of the
 * current message, allocates an AX voice (two for a stereo wave) and starts it with its pitch,
 * level, pan, aux sends, envelopes and LFOs. `layer_offset` points at the layer's offset in the
 * program (SasndProgram.layer_offset). */
/* @orig main 0x8005DCEC */
void sasnd_key_on(const u8* layer_offset, u8 channel) {
    SasndWork* work;
    SasndChannel* ch;
    SasndProgram* program;
    SasndLayer* layer;
    SasndTone* tone;
    SasndVoice* v;
    SasndWave wave;
    AXPBADDR addr;
    AXPBADPCM adpcm;
    AXPBADPCMLOOP adpcm_loop;
    u32 offset;
    u32 note;
    u32 velocity;
    u32 wave_id;
    u32 address;
    u32 current;
    u32 loop_address;
    u32 end_address;
    s32 voice;
    s32 voice2;
    s32 second_ok;
    s32 ok;
    s32 semitones;
    s32 fine;
    s32 bend;
    s32 pitch;
    s32 aux_a;
    s32 aux_b;
    s32 pitch_mod_depth;
    s32 volume_mod_depth;
    s32 left_i;
    s32 right_i;
    s16 detune;
    s16 level;
    s16 base;
    s16 left;
    s16 right;
    s16 fader;
    s16 attack;
    f32 level_db;
    u8 priority;
    u8 unit;
    u8 pan;
    u8 span;
    u8 aux_flags;
    u8 p;
    u8 flags;
    int i;

    second_ok = 1;
    tone = NULL;
    voice = -1;
    offset = read_be_u16(layer_offset);
    if (offset == 0) {
        return;
    }
    work = g_sasnd_work;
    ch = &work->channels[channel];
    program = (SasndProgram*)ch->program;
    if (program == NULL) {
        return;
    }
    layer = (SasndLayer*)((u8*)program + offset);
    velocity = (work->msg >> 8) & 0xFF;
    note = (work->msg >> 16) & 0xFF;

    if (program->type == SASND_PROGRAM_KEY_SPLIT) {
        /* key split: the first tone whose highest note is >= the note (past the last one if none) */
        if (velocity >= layer->vel_lo && velocity <= layer->vel_hi) {
            u32 n = read_be_u16(layer->tone_count);
            tone = sasnd_layer_tones(layer);
            if (n > 0) {
                do {
                    if (tone->key_hi >= note) {
                        break;
                    }
                    tone++;
                } while (--n != 0);
            }
        }
    } else if (program->type == SASND_PROGRAM_DRUM_MAP) {
        /* drum map: one tone per note */
        SasndDrumMap* drums = sasnd_layer_drums(layer);
        if ((s32)note <= (s32)drums->key_hi) {
            s32 index = (s32)note - drums->key_lo;
            if (index >= 0) {
                u32 tone_offset = read_be_u16(drums->tone_offset[index]);
                if (tone_offset != 0) {
                    tone = (SasndTone*)((u8*)layer + tone_offset);
                }
            }
        }
    } else {
        /* direct: tone index from the high nibble of the part byte and the note */
        s32 index = (s32)(((work->msg << 3) & 0x780) | note);
        if (index <= (s32)read_be_u16(layer->tone_count)) {
            tone = sasnd_layer_tones(layer) + index;
        }
    }
    if (tone != NULL && program->type != SASND_PROGRAM_KEY_SPLIT) {
        if ((u8)velocity >= layer->vel_lo) {
            if ((u8)velocity <= layer->vel_hi) {
                if (sasnd_exclusive_check(tone) != 0) {
                    tone = NULL;
                }
            } else {
                tone = NULL;
            }
        } else {
            tone = NULL;
        }
    }
    if (tone == NULL) {
        return;
    }

    ok = 1;
    if (ch->skip_silent != 0) {
        if (work->master_level == 0) {
            ok = 0;
        }
        if (ch->part_level == 0) {
            ok = 0;
        }
        if (ch->volume == 0) {
            ok = 0;
        }
    }
    if (!ok || read_be_u16(tone->wave_id) == 0) {
        return;
    }

    if (ch->flags & SASND_CH_SE) {
        if (tone->priority == 10) {
            priority = 11;
        } else {
            priority = (u8)(tone->priority + 11);
        }
    } else {
        priority = (u8)(tone->priority + 11);
    }

    /* pitch: semitones from middle C (key-split programs only) and 1/64 semitone fine tune */
    semitones = (s32)(s8)tone->transpose +
                ((s32)ch->transpose + (program->type != SASND_PROGRAM_KEY_SPLIT ? 0 : (s32)note - 60));
    fine = (s32)(s8)tone->fine_tune + (s32)ch->fine_tune;
    if (tone->random_detune != 0) {
        s32 range = tone->random_detune;
        detune = (s16)(msl_rand() % (range * 2) - range);
        fine += detune;
    } else {
        detune = 0;
    }
    bend = sasnd_pitch_bend(channel, layer->bend_up, layer->bend_down);
    fine += (bend >> 2) & 0x3F;
    semitones += bend >> 8;
    pitch = SASND_FIX16(sasnd_fctiwz(ppc_fmadd(100.0, (f64)semitones, 1.5625 * (f64)fine)));
    if (pitch > 0x09600000) {
        /* more than two octaves up */
        g_sasnd_work->rejected_msg = g_sasnd_work->msg;
    } else {
        voice = sasnd_voice_alloc(priority);
    }
    if (voice == -1) {
        return;
    }

    work = g_sasnd_work;
    v = &work->voices[voice];
    v->state = (ch->flags & SASND_CH_SE) ? SASND_VOICE_SE_ARRANGEMENT : SASND_VOICE_MUSIC;
    v->msg = work->msg;
    v->channel = channel;
    v->tone = tone;
    v->layer = layer;
    v->detune = detune;
    flags = SASND_VF_ON;
    if (ch->flags & SASND_CH_SE) {
        flags |= SASND_VF_SE;
    }
    if (tone->flags & 0x80) {
        flags |= SASND_VF_NO_NOTE_OFF;
    }
    v->flags = flags;
    if (ch->sustain != 0) {
        v->flags |= SASND_VF_SUSTAINED;
    }
    v->exclusive_group = tone->exclusive_group;
    if ((ch->flags & SASND_CH_SE) && tone->priority == 10) {
        v->priority = 0x8B;
    } else {
        v->priority = priority;
    }
    v->exclusive_mode = tone->exclusive_mode & 0xCF;
    v->release_time = SASND_ENV_ATTACK;

    /* port: the wave entry is converted to native order (the original reads it in place) */
    memset(&wave, 0, sizeof(wave));
    wave_id = read_be_u16(tone->wave_id);
    if (wave_id >= 0x100) {
        sasnd_wave_read(&wave, sasnd_wave_entry(work->banks[work->cur_part].tbld, wave_id - 0x100));
    } else {
        /* one looping cycle of a synthetic PCM16 waveform in the driver's ARAM block */
        wave.rate = 44100;
        wave.stereo = 0;
        wave.flags = SASND_WAVE_LOOP;
        wave.loop_start = 0;
        if (wave_id <= 42) {
            wave.size = 200;
            wave.end = 99;
            wave.offset = (wave_id - 1) * 200;
        } else if (wave_id <= 84) {
            wave.size = 400;
            wave.end = 199;
            wave.offset = (wave_id - 43) * 200;
        } else {
            wave.size = 100;
            wave.end = 49;
            wave.offset = (wave_id - 85) * 100;
        }
    }
    AXARTInitSound(&v->sound, v->vpb, 32000);
    level = sasnd_tone_level(layer, tone, channel, (u8)velocity, &level_db, &base);

    right = 0;
    if (wave.stereo == 1) {
        p = tone->pan;
        pan = 4;
        if (p & 0x80) {
            p = ch->pan;
        }
        sasnd_pan_levels_body(s_tables.curve[p], base, &left, &right, level_db);
        level = left;
    } else {
        p = tone->pan;
        if (p & 0x80) {
            p = ch->pan;
        }
        pan = s_tables.curve[p];
    }
    if (g_sasnd_work->stereo == 0) {
        /* mono output: centre the voice and fold the pan into its level */
        if (wave.stereo == 1) {
            level = (s16)sasnd_fctiwz(ppc_fmadds(0.75f, (f32)(left + right), (f32)level));
            pan = 0x40;
        } else {
            /* port: integer divisions as in the original; log10(0) gives infinite levels that the
             * saturating conversion turns into 0x7FFFFFFF / 0x80000000 */
            left_i = sasnd_fctiwz(-20.0 * msl_log10(ppc_msl_sqrt((f64)((127 - pan) / 127))));
            right_i = sasnd_fctiwz(20.0 * msl_log10(ppc_msl_sqrt((f64)(pan / 127))));
            right = (s16)right_i;
            pan = 0x40;
            level = (s16)sasnd_fctiwz(ppc_fmadds(0.75f, (f32)((s16)left_i + right), (f32)level));
        }
    }

    if (tone->fader & 0x80) {
        fader = sasnd_fader_get(g_sasnd_work->channels[channel].fader);
    } else {
        fader = sasnd_fader_get(tone->fader);
    }

    if (tone->channel_aux != 0 || program->type == SASND_PROGRAM_KEY_SPLIT) {
        ch = &g_sasnd_work->channels[channel];
        aux_flags = ch->aux_flags;
        aux_a = sasnd_aux_level(ch->aux_a);
        aux_b = sasnd_aux_level(ch->aux_b);
    } else {
        aux_flags = tone->aux_flags;
        aux_a = sasnd_aux_level(tone->aux_a);
        aux_b = sasnd_aux_level(tone->aux_b);
    }

    p = tone->span;
    if (p & 0x80) {
        p = g_sasnd_work->channels[channel].span;
    }
    span = s_tables.curve[p];

    /* sample format: AX addresses count bytes (PCM8), 16-bit words (PCM16) or nibbles (ADPCM) */
    memset(&adpcm, 0, sizeof(adpcm));
    if ((wave.flags & SASND_WAVE_FORMAT) == SASND_WAVE_PCM16) {
        addr.format = AX_PB_FORMAT_PCM16;
        unit = 2;
        adpcm.gain = 0x800;
    } else if ((wave.flags & SASND_WAVE_FORMAT) == SASND_WAVE_PCM8) {
        addr.format = AX_PB_FORMAT_PCM8;
        unit = 1;
        adpcm.gain = 0x100;
    } else {
        addr.format = AX_PB_FORMAT_ADPCM;
        unit = 4;
        adpcm.gain = wave.adpcm[16];
        for (i = 0; i < 16; i++) {
            adpcm.a[i / 2][i % 2] = wave.adpcm[i];
        }
        adpcm.pred_scale = wave.adpcm[17];
        adpcm.yn1 = wave.adpcm[18];
        adpcm.yn2 = wave.adpcm[19];
    }
    if (read_be_u16(tone->wave_id) >= 0x100) {
        address = wave.offset + g_sasnd_work->banks[g_sasnd_work->cur_part].aram;
    } else {
        address = g_sasnd_work->aram_synth + wave.offset;
    }
    if (unit != 4) {
        address = address / unit;
        current = address;
    } else {
        address = address * 2;
        current = address + 2;
    }
    if (wave.flags & SASND_WAVE_LOOP) {
        addr.loopFlag = AXPBADDR_LOOP_ON;
        if (unit != 4) {
            loop_address = address + wave.loop_start;
            end_address = address + wave.end;
            adpcm_loop.loop_pred_scale = 0;
            adpcm_loop.loop_yn1 = 0;
            adpcm_loop.loop_yn2 = 0;
        } else {
            loop_address = address + wave.loop_start;
            end_address = address + wave.end;
            adpcm_loop.loop_pred_scale = wave.adpcm_loop[0];
            adpcm_loop.loop_yn1 = wave.adpcm_loop[1];
            adpcm_loop.loop_yn2 = wave.adpcm_loop[2];
        }
        AXSetVoiceAdpcmLoop(g_sasnd_work->voices[voice].vpb, &adpcm_loop);
    } else {
        addr.loopFlag = AXPBADDR_LOOP_OFF;
        if (unit != 4) {
            end_address = address + wave.end;
            loop_address = g_sasnd_work->aram_silence / unit;
        } else {
            end_address = address + wave.end;
            loop_address = g_sasnd_work->aram_silence * 2 + 2;
        }
    }
    addr.loopAddressHi = (u16)(loop_address >> 16);
    addr.loopAddressLo = (u16)loop_address;
    addr.endAddressHi = (u16)(end_address >> 16);
    addr.endAddressLo = (u16)end_address;
    addr.currentAddressHi = (u16)(current >> 16);
    addr.currentAddressLo = (u16)current;
    v = &g_sasnd_work->voices[voice];
    AXSetVoiceAddr(v->vpb, &addr);
    AXSetVoiceAdpcm(v->vpb, &adpcm);
    AXSetVoiceSrcType(v->vpb, AX_SRC_TYPE_LINEAR);

    sasnd_voice_init_articulators(v);
    sasnd_lfo_init(&v->pitch_mod.lfo, tone->pitch_lfo_wave, read_be_f32(tone->pitch_lfo_rate));
    sasnd_lfo_init(&v->volume_mod.lfo, tone->volume_lfo_wave, read_be_f32(tone->volume_lfo_rate));

    /* LFO depths: the tone's depth plus the modulation wheel scaled by the layer's sensitivity */
    ch = &g_sasnd_work->channels[channel];
    pitch_mod_depth =
        SASND_FIX16(sasnd_mod_depth(layer->pitch_mod_sense, ch->modulation, read_be_u16(tone->pitch_lfo_depth), 1200));
    v->pitch_mod.cents = pitch_mod_depth;
    volume_mod_depth =
        sasnd_mod_depth(layer->volume_mod_sense, ch->modulation, read_be_u16(tone->volume_lfo_depth), 120);

    v->volume_mod.attenuation = SASND_FIX16(volume_mod_depth);
    v->level = level;
    v->volume.attenuation = SASND_FIX16(level - volume_mod_depth);
    v->panning.pan = pan;
    v->panning.span = span;
    v->pitch.cents = pitch;
    v->aux_a.attenuation = aux_a;
    v->aux_b.attenuation = aux_b;
    attack = read_be_s16(tone->attack_rate);
    if (attack != 0) {
        /* fade in from -96 dB */
        v->volume_env.delta = SASND_FIX16(attack);
        v->volume_env.target = 0;
        v->volume_env.attenuation = SASND_FIX16(-960);
    } else {
        v->volume_env.delta = 0;
        v->volume_env.target = 0;
        v->volume_env.attenuation = 0;
    }
    sasnd_voice_add_articulators(v);
    if (aux_flags & 1) {
        MIXAuxAPreFader(v->vpb);
    } else {
        MIXAuxAPostFader(v->vpb);
    }
    if (aux_flags & 2) {
        MIXAuxBPreFader(v->vpb);
    } else {
        MIXAuxBPostFader(v->vpb);
    }
    MIXSetFader(v->vpb, fader);

    if (wave.stereo == 1) {
        /* the right channel: a second voice on the data that follows the left channel's */
        voice2 = sasnd_voice_alloc(priority);
        if (voice2 != -1) {
            SasndVoice* v2;
            AXPBADDR addr2;
            u32 address2;

            work = g_sasnd_work;
            v = &work->voices[voice];
            v2 = &work->voices[voice2];
            v2->state = v->state;
            v2->msg = v->msg;
            v2->channel = v->channel;
            v2->tone = v->tone;
            v2->layer = v->layer;
            v2->flags = v->flags;
            v2->exclusive_group = v->exclusive_group;
            v2->priority = v->priority;
            v2->exclusive_mode = v->exclusive_mode;
            v2->release_time = v->release_time;
            v2->release_step = v->release_step;
            if (work->stereo != 0) {
                level = right;
                pan = 0x7C;
            }
            AXARTInitSound(&v2->sound, v2->vpb, 32000);
            if ((wave.flags & SASND_WAVE_FORMAT) == SASND_WAVE_PCM16) {
                addr2.format = AX_PB_FORMAT_PCM16;
            } else if ((wave.flags & SASND_WAVE_FORMAT) == SASND_WAVE_PCM8) {
                addr2.format = AX_PB_FORMAT_PCM8;
            } else {
                addr2.format = AX_PB_FORMAT_ADPCM;
            }
            address2 = work->banks[work->cur_part].aram + wave.size + wave.offset;
            if (unit != 4) {
                address2 = address2 / unit;
            } else {
                /* no +2 here: the right voice starts on the frame header (kept as on the console) */
                address2 = address2 * 2;
            }
            if (wave.flags & SASND_WAVE_LOOP) {
                addr2.loopFlag = AXPBADDR_LOOP_ON;
                loop_address = address2 + wave.loop_start;
                end_address = address2 + wave.end;
                AXSetVoiceAdpcmLoop(v2->vpb, &adpcm_loop);
            } else {
                addr2.loopFlag = AXPBADDR_LOOP_OFF;
                if (unit != 4) {
                    loop_address = work->aram_silence / unit;
                    end_address = address2 + wave.end;
                } else {
                    loop_address = work->aram_silence * 2;
                    end_address = address2 + wave.end;
                }
            }
            addr2.loopAddressHi = (u16)(loop_address >> 16);
            addr2.loopAddressLo = (u16)loop_address;
            addr2.endAddressHi = (u16)(end_address >> 16);
            addr2.endAddressLo = (u16)end_address;
            addr2.currentAddressHi = (u16)(address2 >> 16);
            addr2.currentAddressLo = (u16)address2;
            sasnd_voice_init_articulators(v2);
            sasnd_lfo_init(&v2->pitch_mod.lfo, tone->pitch_lfo_wave, read_be_f32(tone->pitch_lfo_rate));
            sasnd_lfo_init(&v2->volume_mod.lfo, tone->volume_lfo_wave, read_be_f32(tone->volume_lfo_rate));
            v2->pitch_mod.cents = pitch_mod_depth;
            v2->volume_mod.attenuation = SASND_FIX16(volume_mod_depth);
            v2->level = level;
            /* the original stores the level minus the LFO depth and then overwrites it */
            v2->volume.attenuation = SASND_FIX16(level - volume_mod_depth);
            v2->volume.attenuation = SASND_FIX16(level);
            v2->panning.pan = pan;
            v2->panning.span = span;
            v2->pitch.cents = pitch;
            v2->aux_a.attenuation = aux_a;
            v2->aux_b.attenuation = aux_b;
            attack = read_be_s16(tone->attack_rate);
            if (attack != 0) {
                v2->volume_env.delta = SASND_FIX16(attack);
                v2->volume_env.target = 0;
                v2->volume_env.attenuation = SASND_FIX16(-960);
            } else {
                v2->volume_env.delta = 0;
                v2->volume_env.target = 0;
                v2->volume_env.attenuation = 0;
            }
            sasnd_voice_add_articulators(v2);
            if (aux_flags & 1) {
                MIXAuxAPreFader(v2->vpb);
            } else {
                MIXAuxAPostFader(v2->vpb);
            }
            if (aux_flags & 2) {
                MIXAuxBPreFader(v2->vpb);
            } else {
                MIXAuxBPostFader(v2->vpb);
            }
            MIXSetFader(v2->vpb, fader);
            AXSetVoiceAddr(v2->vpb, &addr2);
            AXSetVoiceAdpcm(v2->vpb, &adpcm);
            AXSetVoiceSrcType(v2->vpb, AX_SRC_TYPE_LINEAR);
            AXSetVoiceState(v2->vpb, AX_PB_STATE_RUN);
            v2->key_state = SASND_KEY_HELD;
            sasnd_voice_lower_priority(v2);
            v->pair[0] = (u8)voice;
            v->pair[1] = (u8)voice2;
            v2->pair[0] = (u8)voice;
            v2->pair[1] = (u8)voice2;
        } else {
            second_ok = 0;
        }
    }

    if (second_ok != 0) {
        v = &g_sasnd_work->voices[voice];
        AXSetVoiceState(v->vpb, AX_PB_STATE_RUN);
        v->key_state = SASND_KEY_HELD;
        sasnd_voice_lower_priority(v);
    } else {
        sasnd_voice_free((u8)voice);
    }
}

/* Note-off of a voice: SE voices fade out over their release time, the others start the tone's
 * release envelope; the voice's AX priority is lowered by one. */
/* @orig main 0x8005FBDC */
void sasnd_voice_release(u32 voice) {
    SasndVoice* v = &g_sasnd_work->voices[voice];
    s16 rate;

    if (v->state == SASND_VOICE_FREE) {
        return;
    }
    v->key_state = SASND_KEY_RELEASED;
    if (v->state == SASND_VOICE_SE) {
        /* port: divw by zero gives -1 for a negative dividend on the console */
        v->release_step = (v->release_time != 0) ? -960 / (s32)v->release_time : -1;
        if (v->release_step == 0) {
            v->release_step = -1;
        }
    } else {
        rate = read_be_s16(v->tone->release_rate);
        if (rate != 0) {
            v->volume_env.delta = SASND_FIX16(rate);
        } else {
            v->volume_env.delta = SASND_FIX16(-960);
        }
        v->volume_env.target = SASND_FIX16(-960);
        v->release_time = SASND_ENV_RELEASE;
    }
    sasnd_voice_lower_priority(v);
}

/* Stops a voice at once and gives its AX voice back. */
/* @orig main 0x8005FCD8 */
void sasnd_voice_free(u32 voice) {
    SasndVoice* v = &g_sasnd_work->voices[voice];

    if (v->state == SASND_VOICE_FREE) {
        return;
    }
    AXSetVoiceState(v->vpb, AX_PB_STATE_STOP);
    MIXReleaseChannel(v->vpb);
    AXFreeVoice(v->vpb);
    v->vpb = NULL;
    if (v->state == SASND_VOICE_SE) {
        sasnd_se_voice_unlink(voice);
    } else {
        AXARTRemoveSound(&v->sound);
    }
    v->state = SASND_VOICE_FREE;
    v->msg = 0;
    v->key_state = SASND_KEY_NONE;
    if (v->pair[0] == voice) {
        v->pair[0] = 0xFF;
    } else if (v->pair[1] == voice) {
        v->pair[1] = 0xFF;
    }
}

/* Executes one message (see sasnd.h): notes, controllers, program changes, pitch bend and the
 * driver commands of status 0xA0-0xAF. */
/* @orig main 0x8005FDE0 */
void sasnd_execute_message(u32 msg) {
    u32 status = msg >> 24;
    u32 data1 = (msg >> 16) & 0x7F;
    u32 data2 = (msg >> 8) & 0xFF;
    u32 part = msg & 0xF;
    s32 command = (s32)(msg & 0xFF700000);
    u32 code;
    u32 i;

    g_sasnd_work->msg = msg;
    if (status < 0x80) {
        return;
    }
    switch (status & 0xF0) {
        case 0x80:
            sasnd_voice_message(SASND_CODE_NOTE_OFF, 0x0F7F00FF);
            break;
        case 0x90:
            if (data2 != 0) {
                sasnd_channel_message(SASND_CODE_NOTE_ON);
            } else {
                sasnd_voice_message(SASND_CODE_NOTE_OFF, 0x0F7F00FF);
            }
            break;
        case 0xA0:
            switch (status & 0xF) {
                case 0:
                    /* driver commands (data 1) */
                    switch (data1) {
                        case SASND_CMD_SYSTEM:
                            switch (data2) {
                                case 0x01:
                                    sasnd_voices_stop(0xA0000100);
                                    sasnd_se_stop_all();
                                    break;
                                case 0x02:
                                    sasnd_voices_stop(0xA0000200);
                                    break;
                                case 0x03:
                                    sasnd_voices_stop(0xA0000300);
                                    break;
                                case 0x04:
                                    sasnd_se_stop_all();
                                    break;
                                case 0x08:
                                    /* stereo */
                                    g_sasnd_work->stereo = 1;
                                    g_sasnd_work->output_mode = SASND_OUTPUT_STEREO;
                                    if (AXGetMode() != AX_MODE_STEREO) {
                                        AXSetMode(AX_MODE_STEREO);
                                    }
                                    if (MIXGetSoundMode() != 1) {
                                        MIXSetSoundMode(1);
                                    }
                                    break;
                                case 0x09:
                                    /* mono (MIX stays in stereo, the driver folds the pans) */
                                    g_sasnd_work->stereo = 0;
                                    g_sasnd_work->output_mode = SASND_OUTPUT_MONO;
                                    if (AXGetMode() != AX_MODE_STEREO) {
                                        AXSetMode(AX_MODE_STEREO);
                                    }
                                    if (MIXGetSoundMode() != 1) {
                                        MIXSetSoundMode(1);
                                    }
                                    break;
                                case 0x11:
                                    sasnd_voices_stop(0xA0001100);
                                    break;
                                case 0x12:
                                    sasnd_voices_stop(0xA0001200);
                                    break;
                                case 0x13:
                                    sasnd_voices_stop(0xA0001300);
                                    break;
                                case 0x18:
                                case 0x19:
                                    if (!(msg & SASND_MSG_NO_FORWARD)) {
                                        sasnd_seq_command(msg);
                                    }
                                    break;
                                case 0x28:
                                    /* surround */
                                    g_sasnd_work->stereo = 1;
                                    g_sasnd_work->output_mode = SASND_OUTPUT_SURROUND;
                                    if (AXGetMode() != AX_MODE_SURROUND) {
                                        AXSetMode(AX_MODE_SURROUND);
                                    }
                                    if (MIXGetSoundMode() != 2) {
                                        MIXSetSoundMode(2);
                                    }
                                    break;
                                case 0x29:
                                    /* Dolby Pro Logic II */
                                    g_sasnd_work->stereo = 1;
                                    g_sasnd_work->output_mode = SASND_OUTPUT_DPL2;
                                    if (AXGetMode() != AX_MODE_DPL2) {
                                        AXSetMode(AX_MODE_DPL2);
                                    }
                                    if (MIXGetSoundMode() != 3) {
                                        MIXSetSoundMode(3);
                                    }
                                    break;
                            }
                            break;
                        case SASND_CMD_MASTER_LEVEL:
                            g_sasnd_work->master_level = (u8)data2;
                            sasnd_voice_message(SASND_CODE_MASTER_LEVEL, 0);
                            break;
                        case SASND_CMD_PAUSE:
                            sasnd_voice_message_parts(SASND_CODE_PAUSE);
                            if (!(msg & SASND_MSG_NO_FORWARD)) {
                                sasnd_seq_command(msg);
                            }
                            break;
                        case SASND_CMD_RESUME:
                            sasnd_seq_message();
                            break;
                        case SASND_CMD_MUSIC_VOLUME:
                        case SASND_CMD_MUSIC_OFFSET:
                        case SASND_CMD_SE_VOLUME:
                        case SASND_CMD_SE_OFFSET:
                            /* part volume (0x04/0x05 music, 0x10/0x11 SE) */
                            code = (data1 + 0xA000) & 0xFFFF;
                            sasnd_part_level_set((u16)code, SASND_CODE_MUSIC_VOLUME);
                            sasnd_controller_message_parts(SASND_CODE_MUSIC_VOLUME);
                            sasnd_voice_message_parts((u16)code);
                            break;
                        case SASND_CMD_TRANSPOSE:
                            sasnd_controller_message_parts(SASND_CODE_TRANSPOSE);
                            sasnd_voice_message_parts(SASND_CODE_TRANSPOSE);
                            break;
                        case SASND_CMD_SEQ_FADE_IN:
                            sasnd_seq_message();
                            break;
                        case SASND_CMD_SEQ_FADE_OUT:
                            sasnd_seq_message();
                            break;
                        case SASND_CMD_SONG:
                            sasnd_part_load_song(0);
                            break;
                        case SASND_CMD_MUSIC_LEVEL:
                            /* port: data 2 is 7 bits in every message the game builds; larger values would read
                             * sasnd_se.c's tables on the console */
                            g_sasnd_work->parts[part].music_level = s_tables.level[data2 & 0x7F];
                            sasnd_voice_message(SASND_CODE_MUSIC_LEVEL, 0xF);
                            break;
                        case SASND_CMD_CALLBACK:
                            if (g_sasnd_work->command_callback != NULL) {
                                g_sasnd_work->command_callback((s32)part, (s32)data2);
                            }
                            break;
                        case SASND_CMD_SKIP_SILENT:
                        case SASND_CMD_KEY_ALWAYS:
                            /* 0x28: no key-on while a level is 0, 0x29: key-on always */
                            for (i = 0; (u8)i < 4; i++) {
                                u8 c = g_sasnd_work->channel_map[part][data2 & 0xFF][(u8)i];
                                if (c != 0xFF) {
                                    g_sasnd_work->channels[c].skip_silent = (u8)(0x29 - data1);
                                }
                            }
                            break;
                        case SASND_CMD_MSGS_PER_UPDATE:
                            g_sasnd_work->msgs_per_update = (u8)data2;
                            break;
                        case SASND_CMD_MASTER_DB:
                            g_sasnd_work->master_volume = g_sasnd_work->master_volume_next;
                            sasnd_voice_message(SASND_CODE_MASTER_LEVEL, 0);
                            break;
                        case SASND_CMD_PART_MUSIC_DB:
                            sasnd_part_level_set(SASND_CODE_PART_MUSIC_DB, SASND_CODE_PART_MUSIC_DB);
                            sasnd_voice_message_parts(SASND_CODE_PART_MUSIC_DB);
                            break;
                        case SASND_CMD_SE_ARRANGEMENT:
                            sasnd_part_load_se_arrangement();
                            break;
                        case SASND_CMD_SONG_RESTART:
                            sasnd_part_load_song(1);
                            break;
                        case SASND_CMD_PART_SE_DB:
                            sasnd_part_level_set(SASND_CODE_PART_SE_DB, SASND_CODE_PART_MUSIC_DB);
                            sasnd_voice_message_parts(SASND_CODE_PART_SE_DB);
                            break;
                    }
                    break;
                case 4:
                    /* aux effects: 0xA470 selects the bank, 0xA400 the effect */
                    if (command == (s32)0xA4700000) {
                        g_sasnd_work->fx_bank_request = (u8)data2;
                    } else if (command == (s32)0xA4000000) {
                        sasnd_fx_setup(g_sasnd_work->fx_bank_request, (u8)data2);
                    }
                    break;
                case 5:
                case 6:
                case 7:
                    sasnd_se_execute_message();
                    break;
                case 8:
                case 9:
                case 10:
                case 11:
                case 12:
                case 13:
                    sasnd_seq_message();
                    break;
            }
            break;
        case 0xB0:
            /* control change */
            switch (data1) {
                case 0:
                    sasnd_channel_message(SASND_CODE_BANK_SELECT);
                    break;
                case 1:
                case 2:
                    code = (data1 + SASND_CODE_BANK_SELECT) & 0xFFFF;
                    sasnd_channel_message((u16)code);
                    sasnd_voice_message((u16)code, 0x0F00000F);
                    break;
                case 7:
                    sasnd_channel_message(SASND_CODE_VOLUME);
                    sasnd_voice_message(SASND_CODE_VOLUME, 0x0F00000F);
                    break;
                case 10:
                    sasnd_channel_message(SASND_CODE_PAN);
                    sasnd_voice_message(SASND_CODE_PAN, 0x0F00000F);
                    break;
                case 13:
                    sasnd_channel_message(SASND_CODE_AUX_A);
                    sasnd_voice_message(SASND_CODE_AUX_A, 0x0F00000F);
                    break;
                case 14:
                    /* the voices are updated with the aux A code (as in the original) */
                    sasnd_channel_message(SASND_CODE_AUX_B);
                    sasnd_voice_message(SASND_CODE_AUX_A, 0x0F00000F);
                    break;
                case 0x27:
                    sasnd_channel_message(SASND_CODE_VOLUME);
                    break;
                case 0x2A:
                    sasnd_channel_message(SASND_CODE_PAN);
                    break;
                case 0x2D:
                    sasnd_channel_message(SASND_CODE_AUX_A);
                    break;
                case 0x2E:
                    sasnd_channel_message(SASND_CODE_AUX_B);
                    break;
                case 0x40:
                    sasnd_channel_message(SASND_CODE_SUSTAIN);
                    sasnd_voice_message(SASND_CODE_SUSTAIN, 0x0F00000F);
                    break;
                case 0x78:
                    /* all sound off */
                    sasnd_voice_message(SASND_CODE_ALL_SOUND_OFF, 0xF);
                    break;
            }
            break;
        case 0xC0: {
            /* program change: only if the bank has that program */
            SasndWork* work = g_sasnd_work;
            u32 m = work->msg;
            u32 p = m & 0xF;
            u32 slot = (m >> 24) & 0xF;
            u8* tbld = work->banks[p].tbld;
            u8 c = work->channel_map[p][slot][0];
            u8* banks_table;
            u8* entry;
            u32 j;

            if (c == 0xFF) {
                break;
            }
            if (work->channels[c].flags & SASND_CH_FIXED_PROGRAM) {
                break;
            }
            banks_table = sasnd_tbld_table(tbld, SASND_TBLD_PROGRAMS);
            entry = banks_table;
            for (j = 0; (u8)j <= work->channels[c].bank_select; j++) {
                entry += 2;
            }
            if ((u32)(read_be_u16(banks_table + read_be_u16(entry)) >> 8) < ((m >> 16) & 0x7F)) {
                break;
            }
            sasnd_channel_message(SASND_CODE_PROGRAM_CHANGE);
            for (j = 0; (u8)j < 4; j++) {
                if (g_sasnd_work->channel_map[p][slot][(u8)j] != 0xFF) {
                    sasnd_channel_set_program((u8)p, g_sasnd_work->channel_map[p][slot][(u8)j]);
                }
            }
            break;
        }
        case 0xE0:
            sasnd_channel_message(SASND_CODE_PITCH_BEND);
            sasnd_voice_message(SASND_CODE_PITCH_BEND, 0x0F00000F);
            break;
    }
}
