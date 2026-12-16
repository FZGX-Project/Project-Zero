/* sasnd_se.c - the sound-effect slots of the sasnd driver (main.dol 0x8006060C-0x800632FF; the original file
 * name is not known): sasnd_se_command builds the slot commands the game queues, sasnd_se_execute_message runs them
 * (select a sound effect, key it on and off, volume, pan, pitch); a key-on of an active slot keys the tracks of its
 * sound effect whose key range holds the key and stops the others (sasnd_se_track_key_on). Structures in sasnd_se.h;
 * more in docs/AUDIO.md. */
/* Subsystem document: docs/game/sound.md */
/* clang-format off */
#include "game.h"
#include "dol/sasnd_se.h"
#include "dol/msl_math.h"
#include "dol/sasnd.h"
#include "dol/sasnd_voice.h"
#include "dolphin/mix.h"
/* clang-format on */

/* This file's copies of the fader table (0.1 dB, main.dol 0x80092B38) and of the pan curve
 * (0x80092B58), in console order: fader indices past 15 read the pan curve as s16 (sasnd_se_fader_get). */
static const struct {
    s16 fader[16];
    u8 curve[128]; /* MIDI pan / span value -> AX pan / span */
} s_se_tables = {
    {-900, -420, -390, -360, -330, -300, -270, -240, -210, -180, -150, -120, -90, -60, -30, 0},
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
};

/* The sound-effect slots. */
static SasndSeSlot s_se_slots[SASND_SE_SLOTS];

static void sasnd_se_track_key_on(u8 key, SasndSeTrack* track, u8 slot_no, u8 track_index);

/* Fader table entry `index`. port: indices past the 16 entries read the pan curve as big-endian
 * s16 like the console's lhax; past that the console reads the driver's version string (0). */
static s16 sasnd_se_fader_get(u32 index) {
    if (index < 16) {
        return s_se_tables.fader[index];
    }
    if (index < 16 + 64) {
        return read_be_s16(&s_se_tables.curve[(index - 16) * 2]);
    }
    return 0;
}

/* First segment of curve `curve` of `track` whose highest key is >= `key` (or the one after the
 * last); *start: the first key of that segment (left unchanged by the first segment). */
static u8* sasnd_se_curve_find(SasndSeTrack* track, int curve, u8 key, u8* start, u32 stride) {
    u8* seg = (u8*)track->curves + track->curves[curve].offset;
    u32 count = track->curves[curve].count;
    u32 i;

    for (i = 0; (u8)i < count; i++) {
        if (key <= seg[0]) {
            break;
        }
        *start = (u8)(seg[0] + 1);
        seg += stride;
    }
    return seg;
}

/* Value of a pan-like curve (pan, span) at `key` plus the slot's offset (centred on 0x40), 0..127. */
static s16 sasnd_se_curve_pan(SasndSeTrack* track, int curve, u8 key, u8 offset) {
    u8 start = track->key_lo;
    SasndSeSegment* seg = (SasndSeSegment*)sasnd_se_curve_find(track, curve, key, &start, sizeof(SasndSeSegment));
    s32 value = sasnd_fctiwz((f64)seg->base + (f64)(read_be_s16(seg->slope) * ((s32)key - (s32)start)) * (1.0 / 256.0));
    s16 pan = (s16)(offset + value - 0x40);

    if (pan < 0) {
        pan = 0;
    } else if (pan > 0x7F) {
        pan = 0x7F;
    }
    return pan;
}

/* Pitch ratio of a track at `key` (pitch curve, slot pitch and fine tune): 2^(cents / 1200). */
static f64 sasnd_se_track_ratio(SasndSeTrack* track, SasndSeSlot* slot, u8 key) {
    u8 start = track->key_lo;
    SasndSePitchSegment* seg = (SasndSePitchSegment*)sasnd_se_curve_find(track, SASND_SE_CURVE_PITCH, key, &start,
                                                                         sizeof(SasndSePitchSegment));
    f64 slope = (f64)(read_be_s16(seg->slope) * ((s32)key - (s32)start)) * (1.0 / 256.0);
    f64 fine = 1.5625 * (f64)((s32)slot->fine - 0x40);
    f64 base = (f64)((s32)read_be_u16(seg->base) - 0xC00) + slope;
    f64 cents = 3.125 * base + ppc_fmadd(100.0, (f64)((s32)slot->pitch - 0x40), fine);

    if (cents != 0.0) {
        cents = cents / 1200.0;
    }
    return msl_pow(2.0, cents);
}

/* Stops the voices of a playing track. */
static void sasnd_se_track_stop(SasndSeTrackState* state) {
    if (state->state == SASND_SE_TRACK_PLAYING) {
        if (state->voice[0] != 0xFF) {
            sasnd_voice_release(state->voice[0]);
        }
        if (state->voice[1] != 0xFF) {
            sasnd_voice_release(state->voice[1]);
        }
        state->state = SASND_SE_TRACK_IDLE;
    }
}

/* Keys every track of a slot's sound effect whose key range holds `key` (0: none) and stops the
 * others; remembers the key. */
static void sasnd_se_slot_play(u32 slot_no, u8 key) {
    SasndSeSlot* slot = &s_se_slots[slot_no];
    SasndSeTrack* track = slot->tracks;
    u32 i;

    for (i = 0; (u8)i <= slot->last_track; i++) {
        if (track->key_lo <= key && track->key_hi >= key && key != 0) {
            sasnd_se_track_key_on(key, track, (u8)slot_no, (u8)i);
        } else {
            sasnd_se_track_stop(&s_se_slots[(u8)slot_no].track[(u8)i]);
        }
        track = (SasndSeTrack*)((u8*)track + track->size);
    }
    slot->key = key;
}

/* After a parameter change: keys the playing sound effect again with the new settings. */
static void sasnd_se_slot_retrigger(u32 slot_no) {
    SasndSeSlot* slot = &s_se_slots[slot_no];
    u8 key;

    if (slot->active == 0) {
        return;
    }
    key = slot->key;
    if (key == 0) {
        return;
    }
    if (slot->active != 0) {
        sasnd_se_slot_play(slot_no, key);
    } else if (g_sasnd_work->error_callback != NULL) {
        g_sasnd_work->error_callback(SASND_ERR_SE_INACTIVE, g_sasnd_work->msg);
    }
}

/* Stops and frees every slot playing from bank slot `bank` (the bank is being unloaded). */
/* @orig main 0x8006060C */
void sasnd_se_stop_bank(u32 bank) {
    SasndSeSlot* slot = s_se_slots;
    u32 i;
    u32 j;

    for (i = 0; i < SASND_SE_SLOTS; i++, slot++) {
        if (bank != slot->bank) {
            continue;
        }
        if (slot->active != 0) {
            SasndSeTrack* track = slot->tracks;
            for (j = 0; (u8)j <= slot->last_track; j++) {
                sasnd_se_track_stop(&s_se_slots[(u8)i].track[(u8)j]);
                track = (SasndSeTrack*)((u8*)track + track->size);
            }
            slot->key = 0;
        } else if (g_sasnd_work->error_callback != NULL) {
            g_sasnd_work->error_callback(SASND_ERR_SE_INACTIVE, g_sasnd_work->msg);
        }
        slot->bank = 0xFF;
        slot->active = 0;
    }
}

/* MIX mode and aux send levels (0.1 dB) of a track at `key`: the aux curves plus the slot's aux
 * offsets. */
/* @orig main 0x80060724 */
static void sasnd_se_track_aux(SasndSeTrack* track, u8 slot_no, u8 key, u32* out_mode, s32* out_aux_a, s32* out_aux_b) {
    SasndSeSlot* slot = &s_se_slots[slot_no];
    SasndSeSegment* seg;
    u8 start = track->key_lo;
    s32 value;

    *out_mode = track->mix_mode;
    seg = (SasndSeSegment*)sasnd_se_curve_find(track, SASND_SE_CURVE_AUX_A, key, &start, sizeof(SasndSeSegment));
    value = seg->base + (((s32)slot->aux_a - 0x40) * 2 + ((read_be_s16(seg->slope) * ((s32)key - start)) >> 8));
    if (value > 0x7F) {
        value = 0x7F;
    } else if (value < 0) {
        value = 0;
    }
    if (value != 0) {
        *out_aux_a = sasnd_fctiwz(10.0 * (20.0 * log10((f32)value / 127.0f)));
    } else {
        *out_aux_a = -904;
    }
    /* the aux B segment search continues from the aux A one's first key (as in the original) */
    seg = (SasndSeSegment*)sasnd_se_curve_find(track, SASND_SE_CURVE_AUX_B, key, &start, sizeof(SasndSeSegment));
    value = seg->base + (((s32)slot->aux_b - 0x40) * 2 + ((read_be_s16(seg->slope) * ((s32)key - start)) >> 8));
    if (value > 0x7F) {
        value = 0x7F;
    } else if (value < 0) {
        value = 0;
    }
    if (value != 0) {
        *out_aux_b = sasnd_fctiwz(10.0 * (20.0 * log10((f32)value / 127.0f)));
    } else {
        *out_aux_b = -904;
    }
}

/* Level of a track at `key` (0.1 dB, at least -96 dB): the volume curve through the bank's velocity
 * curve, the slot volumes and the master level in dB (*out_level_db), on the slot's base level
 * (*out_base). */
/* @orig main 0x80060950 */
static s16 sasnd_se_track_level(SasndSeTrack* track, u8 key, u8 slot_no, f32* out_level_db, s16* out_base) {
    SasndWork* work = g_sasnd_work;
    SasndSeSlot* slot = &s_se_slots[slot_no];
    SasndSeSegment* seg;
    u8 start = track->key_lo;
    u8* curve;
    s32 velocity;
    s32 level;
    f32 db;
    f32 total;
    u32 i;

    seg = (SasndSeSegment*)sasnd_se_curve_find(track, SASND_SE_CURVE_VOLUME, key, &start, sizeof(SasndSeSegment));
    velocity = ((read_be_s16(seg->slope) * ((s32)key - start)) >> 8) + seg->base;
    curve = ((SasndSeVelocityCurves*)sasnd_tbld_table(work->banks[slot->bank].tbld, SASND_TBLD_CURVES))
                ->curve[SASND_SE_VELOCITY_CURVE];
    for (i = 0; (u8)i < (u32)velocity; i++) {
        curve++;
    }
    if (*curve != 0) {
        db = (f32)(20.0 * msl_log10((f32)*curve / 255.0f));
    } else {
        db = -960.0f;
    }
    if (slot->volume != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)slot->volume / 127.0f));
    } else {
        db = -960.0f;
    }
    if (slot->volume2 != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)slot->volume2 / 127.0f));
    } else {
        db = -960.0f;
    }
    level = work->se_slot_volume[slot_no];
    if (work->master_level != 0) {
        total = db + (f32)(20.0 * msl_log10((f32)work->master_level / 127.0f));
    } else {
        total = -960.0f;
    }
    *out_level_db = total;
    level = level + work->master_volume;
    *out_base = (s16)level;
    level = level + sasnd_fctiwz(10.0f * total);
    if ((s16)level < -960) {
        level = -960;
    }
    return (s16)level;
}

/* A voice of a slot was freed: forgets it in its track. */
/* @orig main 0x80060BDC */
void sasnd_se_voice_unlink(u32 voice) {
    SasndVoice* v = &g_sasnd_work->voices[voice];
    SasndSeTrackState* state = &s_se_slots[v->se_slot].track[v->se_track];

    if (voice == state->voice[0]) {
        state->voice[0] = 0xFF;
        state->state = SASND_SE_TRACK_IDLE;
        return;
    }
    if (voice == state->voice[1]) {
        state->voice[1] = 0xFF;
        state->state = SASND_SE_TRACK_IDLE;
    }
}

/* Key-on of one track of a slot: starts its voice(s) (two for a stereo wave) with MIX levels, pan and
 * sample rate from the track's curves. A playing track is retuned instead, unless its flag bit 1 is
 * set (then new voices start; with bit 0 too, nothing happens). */
/* @orig main 0x80060C54 */
static void sasnd_se_track_key_on(u8 key, SasndSeTrack* track, u8 slot_no, u8 track_index) {
    SasndWork* work;
    SasndSeSlot* slot;
    SasndSeTrackState* state;
    SasndVoice* v;
    SasndWave wave;
    AXPBADDR addr;
    AXPBADPCM adpcm;
    AXPBADPCMLOOP adpcm_loop;
    AXPBSRC src;
    u32 wave_id;
    u32 mode;
    u32 address;
    u32 current;
    u32 loop_address;
    u32 end_address;
    s32 voice;
    s32 voice2;
    s32 second_ok;
    s32 aux_a;
    s32 aux_b;
    s32 left_i;
    s32 right_i;
    s32 ratio_hi;
    s32 ratio_lo;
    f64 ratio;
    f32 level_db;
    s16 level;
    s16 base;
    s16 left;
    s16 right;
    s16 fader;
    s16 pan_value;
    s16 span;
    s16 pan;
    u8 unit;
    int i;

    second_ok = 1;
    voice = -1;
    slot = &s_se_slots[slot_no];
    work = g_sasnd_work;
    wave_id = read_be_u16(track->wave_id);
    /* The track's wave: entry wave_id - 0x100 of the slot's bank wave table, or below 0x100 a synthetic
     * looping waveform of the driver. */
    /* port: the wave entry is converted to native order (the original reads it in place) */
    memset(&wave, 0, sizeof(wave));
    if (wave_id >= 0x100) {
        sasnd_wave_read(&wave, sasnd_wave_entry(work->banks[slot->bank].tbld, wave_id - 0x100));
    } else {
        /* Synthetic waveforms: 44100 Hz PCM16 loops in three size groups (ids up to 42, 43-84, 85 and up). */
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
    state = &s_se_slots[slot_no].track[track_index];

    if (state->state != SASND_SE_TRACK_IDLE &&
        (track->flags & SASND_SE_TRACK_NEW_VOICES) != SASND_SE_TRACK_NEW_VOICES) {
        /* playing, flag bit 1 clear: retune the playing voice(s) */
        f32 ratio_f;
        SasndVoice* v0;
        s16 track_level;

        /* Retune: new ratio (at most 4.0), level, span and aux sends for the playing voice(s). */
        v0 = &g_sasnd_work->voices[state->voice[0]];
        ratio_f = (f32)sasnd_se_track_ratio(track, slot, key);
        if (ratio_f > 4.0f) {
            ratio_f = 4.0f;
        }
        AXSetVoiceSrcRatio(v0->vpb, ratio_f);
        track_level = sasnd_se_track_level(track, key, slot_no, &level_db, &base);
        span = (s16)s_se_tables.curve[sasnd_se_curve_pan(track, SASND_SE_CURVE_SPAN, key, slot->span)];
        sasnd_se_track_aux(track, slot_no, key, &mode, &aux_a, &aux_b);
        MIXSetAuxA(v0->vpb, aux_a);
        MIXSetAuxB(v0->vpb, aux_b);
        /* One voice: level, pan and span. Stereo pair: the pan splits the level into the left and
         * right voices' levels. */
        if (state->voice[1] == 0xFF) {
            MIXSetInput(v0->vpb, track_level);
            pan_value = sasnd_se_curve_pan(track, SASND_SE_CURVE_PAN, key, slot->pan);
            MIXSetPan(v0->vpb, (s16)s_se_tables.curve[pan_value]);
            MIXSetSPan(v0->vpb, span);
        } else {
            SasndVoice* v1;
            pan_value = sasnd_se_curve_pan(track, SASND_SE_CURVE_PAN, key, slot->pan);
            sasnd_pan_levels(s_se_tables.curve[pan_value], base, &left, &right, level_db);
            MIXSetInput(v0->vpb, left);
            MIXSetSPan(v0->vpb, span);
            v1 = &g_sasnd_work->voices[state->voice[1]];
            AXSetVoiceSrcRatio(v1->vpb, ratio_f);
            MIXSetInput(v1->vpb, right);
            MIXSetSPan(v1->vpb, span);
            MIXSetAuxA(v1->vpb, aux_a);
            MIXSetAuxB(v1->vpb, aux_b);
        }
        return;
    }

    /* A playing track with both SASND_SE_TRACK_NEW_VOICES and SASND_SE_TRACK_KEEP gets no new voice:
     * nothing happens. */
    if (!((track->flags & SASND_SE_TRACK_NEW_VOICES) && (track->flags & SASND_SE_TRACK_KEEP) &&
          state->state == SASND_SE_TRACK_PLAYING)) {
        voice = sasnd_voice_alloc(s_se_slots[slot_no].priority);
    }
    if (voice < 0) {
        return;
    }

    level = sasnd_se_track_level(track, key, slot_no, &level_db, &base);
    right = 0;
    /* Stereo wave: the pan splits the level into left and right; the left voice is panned far left (4). */
    if (wave.stereo == 1) {
        pan = 4;
        pan_value = sasnd_se_curve_pan(track, SASND_SE_CURVE_PAN, key, slot->pan);
        sasnd_pan_levels(s_se_tables.curve[pan_value], base, &left, &right, level_db);
        level = left;
    } else {
        pan_value = sasnd_se_curve_pan(track, SASND_SE_CURVE_PAN, key, slot->pan);
        pan = s_se_tables.curve[pan_value];
    }
    if (g_sasnd_work->stereo == 0) {
        /* mono output: centre the voice and fold the pan into its level */
        if (wave.stereo == 1) {
            level = (s16)sasnd_fctiwz(ppc_fmadds(0.75f, (f32)(left + right), (f32)level));
            pan = 0x40;
        } else {
            /* port: integer divisions and infinite levels as in sasnd_key_on */
            left_i = sasnd_fctiwz(-20.0 * msl_log10(ppc_msl_sqrt((f64)((127 - pan) / 127))));
            left = (s16)left_i;
            right_i = sasnd_fctiwz(20.0 * msl_log10(ppc_msl_sqrt((f64)(pan / 127))));
            right = (s16)right_i;
            pan = 0x40;
            level = (s16)sasnd_fctiwz(ppc_fmadds(0.75f, (f32)(left + right), (f32)level));
        }
    }

    fader = sasnd_se_fader_get(track->fader);
    sasnd_se_track_aux(track, slot_no, key, &mode, &aux_a, &aux_b);
    span = (s16)s_se_tables.curve[sasnd_se_curve_pan(track, SASND_SE_CURVE_SPAN, key, slot->span)];

    /* The voice becomes a sound-effect voice (SASND_VOICE_SE) of this slot and track. */
    state->voice[0] = (u8)voice;
    state->flags = track->flags;
    v = &g_sasnd_work->voices[voice];
    v->msg = 0;
    v->state = SASND_VOICE_SE;
    v->flags = 0;
    v->exclusive_group = 0;
    v->priority = 0x1E;
    v->exclusive_mode = 0;
    v->release_time = track->release_time;
    v->release_step = 0;
    v->se_slot = slot_no;
    v->se_track = track_index;
    MIXInitChannel(v->vpb, mode, level, aux_a, aux_b, pan, span, fader);

    /* AX sample format; unit is the bytes per sample for PCM, 4 marks ADPCM (addresses in nibbles). */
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
    /* ARAM byte address of the wave: in the slot's bank, or in the driver's synthetic waveform block. */
    if (read_be_u16(track->wave_id) >= 0x100) {
        address = wave.offset + g_sasnd_work->banks[s_se_slots[slot_no].bank].aram;
    } else {
        address = g_sasnd_work->aram_synth + wave.offset;
    }
    /* AX addresses count samples for PCM and nibbles for ADPCM; an ADPCM voice starts after the
     * 2-nibble frame header. */
    if (unit != 4) {
        address = address / unit;
        current = address;
    } else {
        address = address * 2;
        current = address + 2;
    }
    /* A looping wave loops from loop_start (ADPCM with the wave's loop predictor values); a one-shot
     * wave loops on the driver's silent block (aram_silence) once it ends. */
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

    /* sample rate conversion ratio as 16.16; above 4.0 it becomes 4.0 (unless it is a whole number) */
    ratio = sasnd_se_track_ratio(track, slot, key);
    ratio_hi = sasnd_fctiwz(fabs(ratio));
    ratio_lo = sasnd_fctiwz((ratio - (f64)(u16)ratio_hi) * msl_pow(2.0, 16.0));
    if ((u16)ratio_hi >= 4 && (u16)ratio_lo != 0) {
        ratio_hi = 4;
        ratio_lo = 0;
    }
    src.ratioHi = (u16)ratio_hi;
    src.ratioLo = (u16)ratio_lo;
    src.currentAddressFrac = 0;
    src.last_samples[0] = 0;
    src.last_samples[1] = 0;
    src.last_samples[2] = 0;
    src.last_samples[3] = 0;
    v = &g_sasnd_work->voices[voice];
    AXSetVoiceSrc(v->vpb, &src);
    AXSetVoiceAddr(v->vpb, &addr);
    AXSetVoiceAdpcm(v->vpb, &adpcm);
    AXSetVoiceSrcType(v->vpb, AX_SRC_TYPE_LINEAR);

    /* Stereo wave: a second voice plays the right channel, stored after the left one (offset + size). */
    if (wave.stereo == 1) {
        voice2 = sasnd_voice_alloc(s_se_slots[slot_no].priority);
        if (voice2 != -1) {
            SasndVoice* v2;
            AXPBADDR addr2;
            AXPBSRC src2;
            u32 address2;

            /* The right voice is set up like the left one. */
            work = g_sasnd_work;
            state->voice[1] = (u8)voice2;
            state->flags = track->flags;
            v2 = &work->voices[voice2];
            v2->msg = 0;
            v2->state = SASND_VOICE_SE;
            v2->flags = 0;
            v2->exclusive_group = 0;
            v2->priority = 0x1E;
            v2->exclusive_mode = 0;
            v2->release_time = track->release_time;
            v2->release_step = 0;
            v2->se_slot = slot_no;
            v2->se_track = track_index;
            /* Stereo output: the right level, panned far right (0x7C); mono output keeps the centred, folded level. */
            if (work->stereo != 0) {
                level = right;
                pan = 0x7C;
            }
            MIXInitChannel(v2->vpb, mode, level, aux_a, aux_b, pan, span, fader);
            if ((wave.flags & SASND_WAVE_FORMAT) == SASND_WAVE_PCM16) {
                addr2.format = AX_PB_FORMAT_PCM16;
            } else if ((wave.flags & SASND_WAVE_FORMAT) == SASND_WAVE_PCM8) {
                addr2.format = AX_PB_FORMAT_PCM8;
            } else {
                addr2.format = AX_PB_FORMAT_ADPCM;
            }
            address2 = work->banks[s_se_slots[slot_no].bank].aram + wave.size + wave.offset;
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
            src2.ratioHi = (u16)ratio_hi;
            src2.ratioLo = (u16)ratio_lo;
            src2.currentAddressFrac = 0;
            src2.last_samples[0] = 0;
            src2.last_samples[1] = 0;
            src2.last_samples[2] = 0;
            src2.last_samples[3] = 0;
            /* The right voice starts at once; the left one starts below, once both voices exist. */
            AXSetVoiceAddr(v2->vpb, &addr2);
            AXSetVoiceAdpcm(v2->vpb, &adpcm);
            AXSetVoiceSrcType(v2->vpb, AX_SRC_TYPE_LINEAR);
            AXSetVoiceSrc(v2->vpb, &src2);
            AXSetVoiceState(v2->vpb, AX_PB_STATE_RUN);
            v2->key_state = SASND_KEY_HELD;
            /* Link the two voices as the stereo pair. */
            v = &work->voices[voice];
            v->pair[0] = (u8)voice;
            v->pair[1] = (u8)voice2;
            v2->pair[0] = (u8)voice;
            v2->pair[1] = (u8)voice2;
        } else {
            /* No voice for the right channel: the left voice is freed below and nothing plays. */
            second_ok = 0;
        }
    }
    /* Start the (left) voice and mark the track playing, or free it when the right voice was missing. */
    if (second_ok != 0) {
        v = &g_sasnd_work->voices[voice];
        AXSetVoiceState(v->vpb, AX_PB_STATE_RUN);
        v->key_state = SASND_KEY_HELD;
        state->state = SASND_SE_TRACK_PLAYING;
    } else {
        sasnd_voice_free((u8)voice);
    }
}

/* Stops all sound effects (the slots keep their settings). */
/* @orig main 0x800622B0 */
void sasnd_se_stop_all(void) {
    u32 i;
    u32 j;

    for (i = 0; (u8)i < SASND_SE_SLOTS; i++) {
        SasndSeSlot* slot = &s_se_slots[(u8)i];
        for (j = 0; (u8)j < SASND_SE_TRACKS; j++) {
            sasnd_se_track_stop(&slot->track[(u8)j]);
        }
        slot->key = 0;
    }
}

/* Selects sound effect `se_no` of the slot's bank (SasndSeSlot.bank_id) for a slot; a key that is
 * playing is stopped and keyed again with the new sound effect. */
/* @orig main 0x80062360 */
static void sasnd_se_set_program(u32 slot_no, u32 se_no) {
    SasndWork* work = g_sasnd_work;
    SasndSeSlot* slot = &s_se_slots[slot_no];
    SasndSeTable* table;
    u8(*entry)[4]; /* walks last_index, desc_offset[0], desc_offset[1], ... */
    SasndSeDesc* desc;
    s8 bank = -1;
    s8 i;
    u8 key;
    u32 j;

    for (i = 0; i < SASND_BANKS; i++) {
        if (slot->bank_id == work->banks[i].id_se) {
            bank = i;
            break;
        }
    }
    if (bank == -1) {
        if (work->error_callback != NULL) {
            work->error_callback(SASND_ERR_SE_NO_BANK, work->msg);
        }
        return;
    }
    key = slot->key;
    if (key != 0) {
        if (slot->active != 0) {
            SasndSeTrack* track = slot->tracks;
            for (j = 0; (u8)j <= slot->last_track; j++) {
                sasnd_se_track_stop(&s_se_slots[(u8)slot_no].track[(u8)j]);
                track = (SasndSeTrack*)((u8*)track + track->size);
            }
            slot->key = 0;
        } else if (work->error_callback != NULL) {
            work->error_callback(SASND_ERR_SE_INACTIVE, work->msg);
        }
    }
    slot->active = 1;
    table = (SasndSeTable*)sasnd_tbld_table(g_sasnd_work->banks[bank].tbld, SASND_TBLD_SE_TABLE);
    /* the original steps a word pointer from the table start se_no + 1 times (an s8 counter, so at
     * most 128 steps) instead of indexing */
    entry = &table->last_index;
    for (i = 0; (u32)(s32)i <= se_no; i++) {
        entry++;
    }
    desc = (SasndSeDesc*)((u8*)table + read_be_u32(*entry));
    slot->last_track = desc->last_track;
    slot->unk_0D = desc->unk_01;
    slot->volume2 = desc->volume;
    slot->priority = (u8)(desc->priority + 0x15);
    slot->tracks = &desc->first_track;
    slot->bank = (u8)bank;
    if (key != 0) {
        if (slot->active != 0) {
            sasnd_se_slot_play(slot_no, key);
        } else if (g_sasnd_work->error_callback != NULL) {
            g_sasnd_work->error_callback(SASND_ERR_SE_INACTIVE, g_sasnd_work->msg);
        }
    }
}

/* Executes a sound-effect command (status 0xA5-0xA7, slot in data 1 bits 0-3). */
/* @orig main 0x80062654 */
void sasnd_se_execute_message(void) {
    SasndWork* work = g_sasnd_work;
    u32 msg = work->msg;
    u32 slot_no = (msg >> 16) & 0xF;
    u32 value = (msg >> 8) & 0x7F;
    SasndSeSlot* slot = &s_se_slots[slot_no];

    switch ((s32)(msg & 0xFF700000)) {
        case (s32)SASND_SE_CMD_PROGRAM:
            sasnd_se_set_program(slot_no, value);
            break;
        case (s32)SASND_SE_CMD_VOLUME:
            slot->volume = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_PAN:
            slot->pan = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_SPAN:
            slot->span = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_AUX_A:
            slot->aux_a = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_AUX_B:
            slot->aux_b = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_BANK:
            slot->bank_id = (u8)value;
            break;
        case (s32)SASND_SE_CMD_KEY_HIGH:
            /* keys 0x80-0xFF */
            value += 0x80;
            /* fall through */
        case (s32)SASND_SE_CMD_KEY:
            /* key on (0: off) */
            if (slot->active != 0) {
                sasnd_se_slot_play(slot_no, (u8)value);
            } else if (work->error_callback != NULL) {
                work->error_callback(SASND_ERR_SE_INACTIVE, msg);
            }
            break;
        case (s32)SASND_SE_CMD_PITCH:
            slot->pitch = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_FINE:
            slot->fine = (u8)value;
            sasnd_se_slot_retrigger(slot_no);
            break;
        case (s32)SASND_SE_CMD_SLOT_DB:
            work->se_slot_volume[slot_no] = work->se_slot_volume_next[slot_no];
            sasnd_se_slot_retrigger(slot_no);
            break;
    }
}

/* Sends a sound-effect command to the driver queue (main.rel sound unit): `command` is the
 * message template (0xA5000000.. 0xA7200000), `value` its parameter. Returns the queue's result, -2
 * for an unknown command. */
/* @orig main 0x80063094 */
s32 sasnd_se_command(u32 slot, s32 command, u32 value) {
    u32 base = (slot & 0xF) << 16;
    u32 msg = base + (u32)command;
    s32 result;

    switch (command) {
        case (s32)SASND_SE_CMD_PROGRAM:
            /* select the bank (value bits 8-14), then the sound effect */
            result = sasnd_queue_put(base + SASND_SE_CMD_BANK + (value & 0x7F00));
            if (result != 0) {
                return result;
            }
            msg = base + SASND_SE_CMD_PROGRAM + ((value & 0x7F) << 8);
            break;
        case (s32)SASND_SE_CMD_VOLUME:
            msg += (value & 0x7F) << 8;
            break;
        case (s32)SASND_SE_CMD_PAN:
        case (s32)SASND_SE_CMD_SPAN:
        case (s32)SASND_SE_CMD_AUX_A:
        case (s32)SASND_SE_CMD_AUX_B:
        case (s32)SASND_SE_CMD_PITCH:
        case (s32)SASND_SE_CMD_FINE:
            /* signed parameters, centred on 0x40 */
            msg += ((value + 0x40) & 0x7F) << 8;
            break;
        case (s32)SASND_SE_CMD_KEY:
            /* key: bit 7 selects command 0xA610 */
            msg = ((value << 13) & 0x100000) + msg + ((value & 0x7F) << 8);
            break;
        case (s32)SASND_SE_CMD_SLOT_DB:
            g_sasnd_work->se_slot_volume_next[slot & 0xF] = (s16)value;
            break;
        default:
            return -2;
    }
    return sasnd_queue_put(msg);
}

/* Resets the sound-effect slots. */
/* @orig main 0x800631EC */
void sasnd_se_init(void) {
    u32 i;
    u32 j;

    for (i = 0; (u8)i < SASND_SE_SLOTS; i++) {
        SasndSeSlot* slot = &s_se_slots[(u8)i];
        slot->bank = 0xFF;
        slot->active = 0;
        slot->volume = 0x7F;
        slot->pan = 0x40;
        slot->span = 0x40;
        slot->aux_a = 0x40;
        slot->aux_b = 0x40;
        slot->pitch = 0x40;
        slot->fine = 0x40;
        slot->key = 0;
        slot->last_track = 0;
        slot->unk_0D = 0;
        slot->volume2 = 0;
        slot->priority = 0;
        slot->tracks = NULL;
        for (j = 0; (u8)j < SASND_SE_TRACKS; j++) {
            slot->track[(u8)j].state = SASND_SE_TRACK_IDLE;
            slot->track[(u8)j].flags = 0;
            slot->track[(u8)j].voice[0] = 0xFF;
            slot->track[(u8)j].voice[1] = 0xFF;
        }
    }
}
