/* sasnd.c - the system part of the sasnd sound driver (main.dol 0x8006331C-0x8006A3DB; the original file name
 * is not known): the aux effects (sasnd_fx_setup), the controller and voice messages of the parts, the MIDI channel
 * set-up of the parts' songs and SE arrangements, the bank loader (sasnd_bank_load_file, sasnd_bank_load), the
 * message queue the game writes (sasnd_queue_put, sasnd_send_command, sasnd_send_control), the driver's update
 * (sasnd_update), start and shut-down (sasnd_init, sasnd_quit), the sequencer (sasnd_seq_*) and the external voices
 * (sasnd_ext_*). The structures are in sasnd.h; more in docs/AUDIO.md. */
/* Subsystem document: docs/game/sound.md */
/* clang-format off */
#include "game.h"
#include "dol/sasnd.h"
#include "dol/msl_math.h"
#include "dol/sasnd_voice.h"
#include "dol/sasnd_se.h"
#include "dol/osalloc.h"
#include "dolphin/axfx.h"
#include "dolphin/mix.h"
/* clang-format on */

/* The driver state (s_sasnd_work, set by sasnd_init). */
SasndWork* g_sasnd_work;

/* Set while an ARQ copy of the loader is in flight (sasnd_arq_done
 * clears it). */
static volatile s32 s_arq_busy;

/* The loader's ARQ request. */
static ARQRequest s_arq_load_request;

/* The aux effects, one of each kind per aux bus. */
static AXFX_DELAY s_fx_b_delay;
static AXFX_DELAY s_fx_a_delay;
static AXFX_CHORUS s_fx_b_chorus;
static AXFX_CHORUS s_fx_a_chorus;
static AXFX_REVERBHI s_fx_b_reverb_hi;
static AXFX_REVERBHI s_fx_a_reverb_hi;
static AXFX_REVERBSTD s_fx_b_reverb_std;
static AXFX_REVERBSTD s_fx_a_reverb_std;

/* Heap the aux effects allocate from (see heap_check use in sasnd_fx_setup). */
static s32 sasnd_fx_heap_free(void) {
    if (g_sasnd_work->fx_heap == HEAP_NONE) {
        return heap_check(g_main_heap);
    }
    return heap_check(g_sasnd_work->fx_heap);
}

/* Shuts the aux A effect of type `type` down. */
static void sasnd_fx_a_shutdown(u8 type) {
    if (type == SASND_FX_REVERB_STD) {
        AXFXReverbStdShutdown(&s_fx_a_reverb_std);
    } else if (type == SASND_FX_REVERB_HI) {
        AXFXReverbHiShutdown(&s_fx_a_reverb_hi);
    } else if (type == SASND_FX_CHORUS) {
        AXFXChorusShutdown(&s_fx_a_chorus);
    } else if (type == SASND_FX_DELAY) {
        AXFXDelayShutdown(&s_fx_a_delay);
    }
}

/* Shuts the aux B effect of type `type` down. */
static void sasnd_fx_b_shutdown(u8 type) {
    if (type == SASND_FX_REVERB_STD) {
        AXFXReverbStdShutdown(&s_fx_b_reverb_std);
    } else if (type == SASND_FX_REVERB_HI) {
        AXFXReverbHiShutdown(&s_fx_b_reverb_hi);
    } else if (type == SASND_FX_CHORUS) {
        AXFXChorusShutdown(&s_fx_b_chorus);
    } else if (type == SASND_FX_DELAY) {
        AXFXDelayShutdown(&s_fx_b_delay);
    }
}

/* Heap bytes AXFXDelayInit needs for the delays (ms) of the three channels. */
static u32 sasnd_fx_delay_need(u32 d0, u32 d1, u32 d2) {
    return ((d0 * 32 - 1) / 160 + ((d2 * 32 - 1) / 160 + (d1 * 32 - 1) / 160)) * 0x280;
}

/* An effect parameter: a big-endian word in 1/1000 units, as f32. */
static f32 sasnd_fx_param(const u8* p) { return (f32)read_be_u32(p) / 1000.0f; }

/* Sets the aux effects up from effect setting `fx_index` of the bank whose SasndBank.id_fx is
 * `bank_id`: the first word holds the aux A and B effect types, then the parameters of A and of B.
 * fx_index 0x7F switches both effects off. Missing heap memory is reported to the error callback. */
/* @orig main 0x8006331C */
void sasnd_fx_setup(u8 bank_id, u8 fx_index) {
    SasndWork* work;
    u8* table;
    u8* entry;
    u8* desc;
    const u8* params;
    u32 bank;
    u32 b_offset;
    u32 i;
    s32 free_bytes;
    s32 need;

    /* Nothing to do for bank_id 0xFF (unless fx_index is 0x7F) or for fx_index 0xFF. */
    bank = 0xFF;
    if (bank_id == 0xFF && fx_index != 0x7F) {
        return;
    }
    if (fx_index == 0xFF) {
        return;
    }
    /* 0x7F switches both aux effects off and forgets the stored setting. */
    if (fx_index == 0x7F) {
        sasnd_fx_a_shutdown(g_sasnd_work->fx_type[0]);
        AXRegisterAuxACallback(NULL, NULL);
        sasnd_fx_b_shutdown(g_sasnd_work->fx_type[1]);
        AXRegisterAuxBCallback(NULL, NULL);
        g_sasnd_work->fx_type[0] = SASND_FX_NONE;
        g_sasnd_work->fx_type[1] = SASND_FX_NONE;
        g_sasnd_work->fx_bank = 0xFF;
        g_sasnd_work->fx_index = 0xFF;
        return;
    }

    /* The loaded bank whose id_fx is bank_id. */
    work = g_sasnd_work;
    for (i = 0; i < SASND_BANKS; i++) {
        if (work->banks[i].id != SASND_BANK_FREE && bank_id == work->banks[i].id_fx) {
            bank = i;
            break;
        }
    }
    /* No such bank: the effects stay as they are. */
    if (bank == 0xFF) {
        return;
    }
    /* The same setting is already active. */
    if (work->fx_bank == bank_id && work->fx_index == fx_index) {
        return;
    }
    /* Word fx_index + 1 of the bank's effect table holds the setting's offset from the table. */
    table = sasnd_tbld_table(work->banks[bank].tbld, SASND_TBLD_FX_TABLE);
    entry = table;
    for (i = 0; i <= fx_index; i++) {
        entry += 4;
    }
    desc = table + read_be_u32(entry);

    /* Stop the old effects; the setting's first two bytes are the new aux A and aux B types. */
    sasnd_fx_a_shutdown(work->fx_type[0]);
    AXRegisterAuxACallback(NULL, NULL);
    sasnd_fx_b_shutdown(g_sasnd_work->fx_type[1]);
    AXRegisterAuxBCallback(NULL, NULL);
    g_sasnd_work->fx_type[0] = desc[0];
    g_sasnd_work->fx_type[1] = desc[1];
    g_sasnd_work->fx_bank = bank_id;
    g_sasnd_work->fx_index = fx_index;

    /* aux A, parameters from desc + 4 */
    free_bytes = sasnd_fx_heap_free();
    work = g_sasnd_work;
    params = desc + 4;
    /* port: the original leaves the offset of the B parameters unset for an unknown A type */
    b_offset = 0;
    /* Each effect starts only when the effect heap has room for it (sasnd_fx_heap_free); otherwise
     * its type becomes SASND_FX_NONE and the error callback gets the missing bytes. */
    switch (work->fx_type[0]) {
        case SASND_FX_REVERB_STD:
            s_fx_a_reverb_std.tempDisableFX = 0;
            s_fx_a_reverb_std.time = sasnd_fx_param(params + 0x0);
            need = (s32)(read_be_u32(params + 0x4) * 0x180 + 0xCD38);
            s_fx_a_reverb_std.preDelay = sasnd_fx_param(params + 0x4);
            s_fx_a_reverb_std.damping = sasnd_fx_param(params + 0x8);
            s_fx_a_reverb_std.coloration = sasnd_fx_param(params + 0xC);
            s_fx_a_reverb_std.mix = sasnd_fx_param(params + 0x10);
            if (need <= free_bytes) {
                AXFXReverbStdInit(&s_fx_a_reverb_std);
                AXRegisterAuxACallback(AXFXReverbStdCallback, &s_fx_a_reverb_std);
            } else {
                work->fx_type[0] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_A_MEMORY, (u32)(need - free_bytes));
                }
            }
            b_offset = 0x14;
            break;
        /* High-quality reverb: the standard reverb's parameters plus crosstalk. */
        case SASND_FX_REVERB_HI:
            s_fx_a_reverb_hi.tempDisableFX = 0;
            s_fx_a_reverb_hi.time = sasnd_fx_param(params + 0x0);
            need = (s32)(read_be_u32(params + 0x4) * 0x180 + 0x13DB0);
            s_fx_a_reverb_hi.preDelay = sasnd_fx_param(params + 0x4);
            s_fx_a_reverb_hi.damping = sasnd_fx_param(params + 0x8);
            s_fx_a_reverb_hi.coloration = sasnd_fx_param(params + 0xC);
            s_fx_a_reverb_hi.mix = sasnd_fx_param(params + 0x10);
            s_fx_a_reverb_hi.crosstalk = sasnd_fx_param(params + 0x14);
            if (need <= free_bytes) {
                AXFXReverbHiInit(&s_fx_a_reverb_hi);
                AXRegisterAuxACallback(AXFXReverbHiCallback, &s_fx_a_reverb_hi);
            } else {
                work->fx_type[0] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_A_MEMORY, (u32)(need - free_bytes));
                }
            }
            b_offset = 0x18;
            break;
        case SASND_FX_CHORUS:
            s_fx_a_chorus.baseDelay = read_be_u32(params + 0x0);
            s_fx_a_chorus.variation = read_be_u32(params + 0x4);
            s_fx_a_chorus.period = read_be_u32(params + 0x8);
            if (free_bytes >= 0x1680) {
                AXFXChorusInit(&s_fx_a_chorus);
                AXRegisterAuxACallback(AXFXChorusCallback, &s_fx_a_chorus);
            } else {
                work->fx_type[0] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_A_MEMORY, (u32)(0x1680 - free_bytes));
                }
            }
            b_offset = 0xC;
            break;
        case SASND_FX_DELAY:
            for (i = 0; i < 3; i++) {
                s_fx_a_delay.delay[i] = read_be_u32(params + 0x0 + i * 4);
                s_fx_a_delay.feedback[i] = read_be_u32(params + 0xC + i * 4);
                s_fx_a_delay.output[i] = read_be_u32(params + 0x18 + i * 4);
            }
            need = (s32)sasnd_fx_delay_need(s_fx_a_delay.delay[0], s_fx_a_delay.delay[1], s_fx_a_delay.delay[2]);
            if (need <= free_bytes) {
                AXFXDelayInit(&s_fx_a_delay);
                AXRegisterAuxACallback(AXFXDelayCallback, &s_fx_a_delay);
            } else {
                work->fx_type[0] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_A_MEMORY, (u32)(need - free_bytes));
                }
            }
            b_offset = 0x24;
            break;
    }

    /* aux B, parameters after those of A */
    free_bytes = sasnd_fx_heap_free();
    work = g_sasnd_work;
    params = desc + b_offset + 4;
    /* Aux B: the same parameter layouts and heap checks as aux A, with the free heap measured again. */
    switch (work->fx_type[1]) {
        case SASND_FX_REVERB_STD:
            s_fx_b_reverb_std.tempDisableFX = 0;
            s_fx_b_reverb_std.time = sasnd_fx_param(params + 0x0);
            need = (s32)(read_be_u32(params + 0x4) * 0x180 + 0xCD38);
            s_fx_b_reverb_std.preDelay = sasnd_fx_param(params + 0x4);
            s_fx_b_reverb_std.damping = sasnd_fx_param(params + 0x8);
            s_fx_b_reverb_std.coloration = sasnd_fx_param(params + 0xC);
            s_fx_b_reverb_std.mix = sasnd_fx_param(params + 0x10);
            if (need <= free_bytes) {
                AXFXReverbStdInit(&s_fx_b_reverb_std);
                AXRegisterAuxBCallback(AXFXReverbStdCallback, &s_fx_b_reverb_std);
            } else {
                work->fx_type[1] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_B_MEMORY, (u32)(need - free_bytes));
                }
            }
            break;
        case SASND_FX_REVERB_HI:
            s_fx_b_reverb_hi.tempDisableFX = 0;
            s_fx_b_reverb_hi.time = sasnd_fx_param(params + 0x0);
            need = (s32)(read_be_u32(params + 0x4) * 0x180 + 0x13DB0);
            s_fx_b_reverb_hi.preDelay = sasnd_fx_param(params + 0x4);
            s_fx_b_reverb_hi.damping = sasnd_fx_param(params + 0x8);
            s_fx_b_reverb_hi.coloration = sasnd_fx_param(params + 0xC);
            s_fx_b_reverb_hi.mix = sasnd_fx_param(params + 0x10);
            s_fx_b_reverb_hi.crosstalk = sasnd_fx_param(params + 0x14);
            if (need <= free_bytes) {
                AXFXReverbHiInit(&s_fx_b_reverb_hi);
                AXRegisterAuxBCallback(AXFXReverbHiCallback, &s_fx_b_reverb_hi);
            } else {
                work->fx_type[1] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_B_MEMORY, (u32)(need - free_bytes));
                }
            }
            break;
        case SASND_FX_CHORUS:
            s_fx_b_chorus.baseDelay = read_be_u32(params + 0x0);
            s_fx_b_chorus.variation = read_be_u32(params + 0x4);
            s_fx_b_chorus.period = read_be_u32(params + 0x8);
            if (free_bytes >= 0x1680) {
                AXFXChorusInit(&s_fx_b_chorus);
                AXRegisterAuxBCallback(AXFXChorusCallback, &s_fx_b_chorus);
            } else {
                work->fx_type[1] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_B_MEMORY, (u32)(0x1680 - free_bytes));
                }
            }
            break;
        case SASND_FX_DELAY:
            for (i = 0; i < 3; i++) {
                s_fx_b_delay.delay[i] = read_be_u32(params + 0x0 + i * 4);
                s_fx_b_delay.feedback[i] = read_be_u32(params + 0xC + i * 4);
                s_fx_b_delay.output[i] = read_be_u32(params + 0x18 + i * 4);
            }
            need = (s32)sasnd_fx_delay_need(s_fx_b_delay.delay[0], s_fx_b_delay.delay[1], s_fx_b_delay.delay[2]);
            if (need <= free_bytes) {
                AXFXDelayInit(&s_fx_b_delay);
                AXRegisterAuxBCallback(AXFXDelayCallback, &s_fx_b_delay);
            } else {
                work->fx_type[1] = SASND_FX_NONE;
                if (g_sasnd_work->error_callback != NULL) {
                    g_sasnd_work->error_callback(SASND_ERR_FX_B_MEMORY, (u32)(need - free_bytes));
                }
            }
            break;
    }
}

/* Pitch bend of a channel scaled to the layer's bend ranges: semitones in bits 8.., 1/256 below. */
/* @orig main 0x80063EF4 */
s32 sasnd_pitch_bend(u8 channel, s8 range_up, s8 range_down) {
    s32 bend = (s32)g_sasnd_work->channels[channel].pitch_bend - 0x40;
    s32 scale = range_up;

    if (bend > 0) {
        bend = bend + 1;
        scale = (s32)range_up << 8;
    } else if (bend < 0) {
        scale = (s32)range_down << 8;
    }
    return (bend * scale) >> 6;
}

/* SasndChannel.part_level of a channel of `part`: the part's music or SE volume plus twice its
 * offset from 0x40, 0..127. */
static u8 sasnd_channel_part_level(u8 part, u8 flags) {
    SasndPart* p = &g_sasnd_work->parts[part];
    u8 volume;
    u8 offset;
    s8 delta = 0;
    s16 level;

    if (flags & SASND_CH_FIXED_PROGRAM) {
        offset = p->se_offset;
        volume = p->se_volume;
    } else {
        offset = p->music_offset;
        volume = p->music_volume;
    }
    if (offset != 0x40) {
        delta = (s8)(((s8)offset - 0x40) << 1);
    }
    level = (s16)((s8)volume + delta);
    if (level < 0) {
        level = 0;
    } else if (level > 0x7F) {
        level = 0x7F;
    }
    return (u8)level;
}

/* Applies a part-wide controller to every channel of `part`: 0x01/0x11 reset the song channels'
 * controllers, 0xA004 recomputes the part levels, 0xA007 transposes the song channels by the
 * message's data 2 - 0x40. */
/* @orig main 0x80063F38 */
void sasnd_part_controller(u16 code, u8 part) {
    s8 transpose = (s8)((s8)((g_sasnd_work->msg >> 8) & 0x7F) - 0x40);
    u32 i;
    u32 j;

    for (i = 0; (u8)i < SASND_SLOTS; i++) {
        for (j = 0; (u8)j < 4; j++) {
            SasndWork* work = g_sasnd_work;
            u8 c = work->channel_map[part][(u8)i][(u8)j];
            SasndChannel* ch;
            if (c == 0xFF) {
                continue;
            }
            ch = &work->channels[c];
            switch (code) {
                case 0x01:
                case 0x11:
                    if (!(ch->flags & SASND_CH_SE)) {
                        ch->pitch_bend = 0x40;
                        ch->sustain = 0;
                        ch->modulation = 0;
                        ch->breath = 0;
                        ch->unk_15 = 0;
                        ch->pan = ch->desc[0xB];
                        ch->transpose = (s8)ch->desc[0xD];
                        ch->fine_tune = (s8)ch->desc[0xE];
                    }
                    break;
                case SASND_CODE_MUSIC_VOLUME:
                    ch->part_level = sasnd_channel_part_level(part, ch->flags);
                    break;
                case SASND_CODE_TRANSPOSE:
                    if (!(ch->flags & SASND_CH_SE)) {
                        ch->transpose = (s8)(ch->transpose_base + transpose);
                    }
                    break;
            }
        }
    }
}

/* sasnd_part_controller on every loaded part. */
/* @orig main 0x8006413C */
void sasnd_controller_all_parts(u16 code) {
    u32 i;

    for (i = 0; (u8)i < SASND_BANKS; i++) {
        if (g_sasnd_work->banks[(u8)i].id != SASND_BANK_FREE) {
            sasnd_part_controller(code, (u8)i);
        }
    }
}

/* sasnd_part_controller on the message's part, or on every loaded part (SASND_MSG_ALL_PARTS). */
/* @orig main 0x800641A8 */
void sasnd_controller_message_parts(u16 code) {
    u32 msg = g_sasnd_work->msg;
    u32 i;

    if (msg & SASND_MSG_ALL_PARTS) {
        for (i = 0; (u8)i < SASND_BANKS; i++) {
            if (g_sasnd_work->banks[(u8)i].id != SASND_BANK_FREE) {
                sasnd_part_controller(code, (u8)i);
            }
        }
    } else {
        sasnd_part_controller(code, (u8)(msg & 0xF));
    }
}

/* Sets a part level from the message (`kind` 0xA004: volumes/offsets from data 2; 0xA034: the
 * prepared 0.1 dB volumes) on the message's part or every loaded part. */
static void sasnd_part_level_set_one(u32 part, u16 code, u16 kind) {
    SasndWork* work = g_sasnd_work;

    if (kind == SASND_CODE_MUSIC_VOLUME) {
        u8 value = (u8)((work->msg >> 8) & 0x7F);
        /* the music volume compares with 4, not 0xA004 (never matches, as on the console) */
        if (code == 0x4) {
            work->parts[part].music_volume = value;
        } else if (code == SASND_CODE_MUSIC_OFFSET) {
            work->parts[part].music_offset = value;
        } else if (code == SASND_CODE_SE_VOLUME) {
            work->parts[part].se_volume = value;
        } else if (code == SASND_CODE_SE_OFFSET) {
            work->parts[part].se_offset = value;
        }
    } else if (kind == SASND_CODE_PART_MUSIC_DB) {
        if (code == SASND_CODE_PART_MUSIC_DB) {
            work->part_music_volume[part] = work->part_music_volume_next[part];
        } else if (code == SASND_CODE_PART_SE_DB) {
            work->part_se_volume[part] = work->part_se_volume_next[part];
        }
    }
}

/* Sets a part's music/SE volume or offset (from data 2), or takes its pending music/SE volume, for the
 * driver command in g_sasnd_work->msg: for the message's part, or with SASND_MSG_ALL_PARTS for every part whose
 * bank slot (same index) is in use. */
/* @orig main 0x80064230 */
void sasnd_part_level_set(u16 code, u16 kind) {
    u32 msg = g_sasnd_work->msg;
    u32 i;

    if (msg & SASND_MSG_ALL_PARTS) {
        for (i = 0; (u8)i < SASND_BANKS; i++) {
            if (g_sasnd_work->banks[(u8)i].id != SASND_BANK_FREE) {
                sasnd_part_level_set_one((u8)i, code, kind);
            }
        }
        return;
    }
    sasnd_part_level_set_one(msg & 0xF, code, kind);
}

/* Applies a channel message (note-on, controller, program change, pitch bend) to the channels of the
 * message's part and channel slot. */
/* @orig main 0x800643F4 */
void sasnd_channel_message(u16 code) {
    u32 msg = g_sasnd_work->msg;
    u32 part = msg & 0xF;
    u32 slot = (msg >> 24) & 0xF;
    u8 data2 = (u8)((msg >> 8) & 0x7F);
    u8 data1 = (u8)((msg >> 16) & 0x7F);
    u32 j;

    for (j = 0; j < 4; j++) {
        SasndWork* work = g_sasnd_work;
        u8 c = work->channel_map[part][slot][j];
        SasndChannel* ch;
        if (c == 0xFF) {
            continue;
        }
        work->cur_part = (u8)part;
        ch = &work->channels[c];
        switch (code) {
            case SASND_CODE_NOTE_ON:
                /* note on: key every layer of the program */
                if ((ch->flags & SASND_CH_ON) && ch->program != NULL) {
                    sasnd_key_on(((SasndProgram*)g_sasnd_work->channels[c].program)->layer_offset[0], c);
                    sasnd_key_on(((SasndProgram*)g_sasnd_work->channels[c].program)->layer_offset[1], c);
                    sasnd_key_on(((SasndProgram*)g_sasnd_work->channels[c].program)->layer_offset[2], c);
                    sasnd_key_on(((SasndProgram*)g_sasnd_work->channels[c].program)->layer_offset[3], c);
                }
                break;
            case SASND_CODE_BANK_SELECT:
                ch->bank_select = data2;
                sasnd_channel_set_program((u8)part, c);
                break;
            case SASND_CODE_MODULATION:
                ch->modulation = data2;
                break;
            case SASND_CODE_BREATH:
                ch->breath = data2;
                break;
            case SASND_CODE_VOLUME:
                ch->volume = data2;
                break;
            case SASND_CODE_PAN:
                ch->pan = data2;
                break;
            case SASND_CODE_AUX_A:
                ch->aux_a = data2;
                break;
            case SASND_CODE_AUX_B:
                ch->aux_b = data2;
                break;
            case SASND_CODE_SUSTAIN:
                if (data2 >= 0x40) {
                    ch->sustain = data2;
                } else {
                    ch->sustain = 0;
                }
                break;
            case SASND_CODE_PROGRAM_CHANGE:
                ch->program_no = data1;
                break;
            case SASND_CODE_PITCH_BEND:
                ch->pitch_bend = data2;
                break;
        }
    }
}

/* sasnd_voice_message on the voices of the message's part, or on all voices (SASND_MSG_ALL_PARTS). */
/* @orig main 0x800647B8 */
void sasnd_voice_message_parts(u16 code) {
    sasnd_voice_message(code, (g_sasnd_work->msg & SASND_MSG_ALL_PARTS) ? 0 : 0xF);
}

/* AX callback: the AX voice of a sasnd voice was taken for a voice of higher priority (the user
 * context is the voice's serial number); frees the sasnd voice. */
/* @orig main 0x800647F0 */
static void sasnd_voice_dropped(void* p) {
    AXVPB* vpb = (AXVPB*)p;
    SasndWork* work = g_sasnd_work;
    u32 i;

    for (i = 0; (u8)i < SASND_VOICES; i++) {
        SasndVoice* v = &work->voices[(u8)i];
        if (v->serial != vpb->userContext || v->state == SASND_VOICE_FREE) {
            continue;
        }
        if (v->state == SASND_VOICE_SE) {
            sasnd_se_voice_unlink((u8)i);
        } else {
            AXARTRemoveSound(&v->sound);
        }
        v = &g_sasnd_work->voices[(u8)i];
        v->vpb = NULL;
        v->state = SASND_VOICE_FREE;
        v->msg = 0;
        v->key_state = SASND_KEY_NONE;
        if (v->pair[0] != 0xFF || v->pair[1] != 0xFF) {
            /* forget the voice in its stereo partner */
            if (v->pair[0] == (u8)i) {
                g_sasnd_work->voices[v->pair[1]].pair[0] = 0xFF;
                g_sasnd_work->voices[v->pair[1]].pair[1] = 0xFF;
            } else if (v->pair[1] == (u8)i) {
                g_sasnd_work->voices[v->pair[0]].pair[0] = 0xFF;
                g_sasnd_work->voices[v->pair[0]].pair[1] = 0xFF;
            }
        }
        v->pair[0] = 0xFF;
        v->pair[1] = 0xFF;
        break;
    }
    /* the original returns 0 (AX ignores it) */
}

/* Acquires an AX voice of `priority` and a free sasnd voice for it; returns the voice or -1. */
/* @orig main 0x8006496C */
s32 sasnd_voice_alloc(u8 priority) {
    AXVPB* vpb;
    s32 voice = -1;
    u32 i;

    vpb = AXAcquireVoice(priority, sasnd_voice_dropped, g_sasnd_work->voice_serial);
    if (vpb != NULL) {
        SasndWork* work = g_sasnd_work;
        for (i = 0; (u8)i < SASND_VOICES; i++) {
            if (work->voices[(u8)i].state == SASND_VOICE_FREE) {
                voice = (u8)i;
                work->voices[voice].vpb = vpb;
                work->voices[voice].serial = g_sasnd_work->voice_serial;
                break;
            }
        }
    }
    g_sasnd_work->voice_serial++;
    if (vpb != NULL && voice == -1) {
        AXFreeVoice(vpb);
    }
    return voice;
}

/* Applies a message to every sounding song/arrangement voice whose note-on message matches the
 * current message in the bits of `mask`: note-off, sustain, level/pitch/pan/aux updates, all
 * sound off. */
/* @orig main 0x80064A30 */
void sasnd_voice_message(u16 code, u32 mask) {
    u32 i;

    for (i = 0; i < SASND_VOICES; i++) {
        SasndWork* work = g_sasnd_work;
        SasndVoice* v = &work->voices[i];
        u8 state = v->state;
        /* Only song and SE-arrangement voices (SASND_VOICE_MUSIC, SASND_VOICE_SE_ARRANGEMENT) take messages here. */
        if (state == SASND_VOICE_FREE || state == SASND_VOICE_SE || state == SASND_VOICE_EXT) {
            continue;
        }
        if ((work->msg & mask) != (v->msg & mask)) {
            continue;
        }
        switch (code) {
            case SASND_CODE_NOTE_OFF:
                /* note off (held by the sustain pedal: remembered) */
                if (v->key_state == SASND_KEY_HELD && (v->flags & SASND_VF_NO_NOTE_OFF) != SASND_VF_NO_NOTE_OFF) {
                    if (v->flags & SASND_VF_SUSTAINED) {
                        v->flags |= SASND_VF_RELEASE;
                    } else {
                        sasnd_voice_release(i);
                    }
                }
                break;
            case SASND_CODE_MASTER_LEVEL:
            case SASND_CODE_MUSIC_VOLUME:
            case SASND_CODE_MUSIC_OFFSET:
            case SASND_CODE_SE_VOLUME:
            case SASND_CODE_SE_OFFSET:
            case SASND_CODE_PART_MUSIC_DB:
            case SASND_CODE_PART_SE_DB:
                sasnd_voice_update_level(i);
                break;
            /* Pause frees only song voices; SE-arrangement voices keep sounding. */
            case SASND_CODE_PAUSE:
                if (state == SASND_VOICE_MUSIC) {
                    sasnd_voice_free(i);
                }
                break;
            case SASND_CODE_TRANSPOSE:
                sasnd_voice_update_pitch(i);
                break;
            case SASND_CODE_MUSIC_LEVEL:
                if (state == SASND_VOICE_MUSIC) {
                    sasnd_voice_update_level(i);
                }
                break;
            case SASND_CODE_MODULATION:
                sasnd_voice_update_modulation(i, 1);
                break;
            case SASND_CODE_BREATH:
                sasnd_voice_update_modulation(i, 2);
                break;
            case SASND_CODE_VOLUME:
                sasnd_voice_update_level(i);
                break;
            /* Only tones with pan bit 0x80 (use the channel's pan) follow the channel's pan. */
            case SASND_CODE_PAN:
                if (v->tone->pan & 0x80) {
                    sasnd_voice_update_pan(i);
                }
                break;
            /* Only tones that take their aux sends from the channel (channel_aux) follow it. */
            case SASND_CODE_AUX_A:
                if (v->tone->channel_aux != 0) {
                    sasnd_voice_update_aux(i);
                }
                break;
            /* Sustain pedal: a voice is held while the channel's pedal is down; when it is let go, a note-off
             * that came meanwhile (SASND_VF_RELEASE) releases the voice. */
            case SASND_CODE_SUSTAIN:
                v->flags &= ~SASND_VF_SUSTAINED;
                if (g_sasnd_work->channels[v->channel].sustain != 0) {
                    v->flags |= SASND_VF_SUSTAINED;
                } else if (v->flags & SASND_VF_RELEASE) {
                    sasnd_voice_release(i);
                }
                break;
            /* All sound off frees the voices of the message's channel slot (low nibble of the status byte). */
            case SASND_CODE_ALL_SOUND_OFF:
                if ((v->msg & 0x0F000000) == (work->msg & 0x0F000000)) {
                    sasnd_voice_free(i);
                }
                break;
            case SASND_CODE_PITCH_BEND:
                sasnd_voice_update_pitch(i);
                break;
        }
    }
}

/* Clears a channel and takes it out of the part's channel map. */
static void sasnd_channel_reset(u8 part, u32 slot, u32 j, SasndChannel* ch) {
    ch->used = 0;
    ch->flags = 0;
    ch->desc = NULL;
    ch->program = NULL;
    ch->skip_silent = 0;
    ch->pitch_bend = 0x40;
    ch->sustain = 0;
    ch->modulation = 0;
    ch->breath = 0;
    ch->unk_15 = 0;
    g_sasnd_work->channel_map[part][slot][j] = 0xFF;
}

/* Frees the channels of `part`: the song channels (`song` 1) or the SE arrangement's (`song` 0). */
/* @orig main 0x80064D4C */
void sasnd_part_reset_channels(u8 part, u8 song) {
    u32 i;
    u32 j;

    for (i = 0; (u8)i < SASND_SLOTS; i++) {
        for (j = 0; (u8)j < 4; j++) {
            SasndWork* work = g_sasnd_work;
            u8 c = work->channel_map[part][(u8)i][(u8)j];
            u8 reset = 0;
            if (c == 0xFF) {
                continue;
            }
            if (work->channels[c].flags & SASND_CH_SE) {
                if (song == 0) {
                    reset = 1;
                }
            } else if (song == 1) {
                reset = 1;
            }
            if (reset) {
                sasnd_channel_reset(part, (u8)i, (u8)j, &g_sasnd_work->channels[c]);
            }
        }
    }
}

/* Looks the channel's program up in its part's bank (bank select, program number), or the bank's
 * fixed program for SASND_CH_FIXED_PROGRAM channels. */
/* @orig main 0x80064E84 */
void sasnd_channel_set_program(u8 part, u8 channel) {
    SasndWork* work = g_sasnd_work;
    SasndChannel* ch = &work->channels[channel];
    u8* tbld = work->banks[part].tbld;
    u8* table;
    u8* list;
    u8* entry;
    u32 offset;
    u32 i;

    if (ch->flags & SASND_CH_FIXED_PROGRAM) {
        offset = read_be_u32(tbld + SASND_TBLD_FIXED_PROGRAM);
        if (offset != 0) {
            ch->program = tbld + offset;
        } else {
            ch->program = NULL;
        }
        return;
    }
    table = sasnd_tbld_table(tbld, SASND_TBLD_PROGRAMS);
    entry = table;
    for (i = 0; i <= ch->bank_select; i++) {
        entry += 2;
    }
    list = table + read_be_u16(entry);
    entry = list;
    for (i = 0; i <= ch->program_no; i++) {
        entry += 2;
    }
    offset = read_be_u16(entry);
    if (offset != 0) {
        ch->program = list + offset;
    } else {
        ch->program = NULL;
    }
}

/* Assigns free channels to the channel descriptors of an arrangement (song or SE arrangement: count
 * byte, then 16-byte descriptors from +8) of `part`. */
/* @orig main 0x80064FDC */
void sasnd_part_setup_channels(u8 part, u8* arrangement) {
    u8* desc = arrangement + 8;
    u32 count = arrangement[0];
    u32 i;
    u32 c;
    u32 j;

    for (i = 0; (u8)i <= count; i++, desc += 16) {
        SasndWork* work;
        SasndChannel* ch;
        u8 found = 0xFF;
        if (!(desc[0] & SASND_CH_ON)) {
            continue;
        }
        work = g_sasnd_work;
        for (c = 0; (u8)c < SASND_CHANNELS; c++) {
            if (work->channels[(u8)c].used == 0) {
                found = (u8)c;
                break;
            }
        }
        if (found == 0xFF) {
            /* port: with no free channel the original writes past the channel table (channel 64,
             * program of channel 255); the loader keeps the channel count <= 64, so this does not
             * happen */
            continue;
        }
        ch = &work->channels[found];
        ch->used = 1;
        ch->flags = desc[0];
        ch->bank_select = desc[2];
        ch->program_no = desc[3];
        ch->fader = desc[0xA];
        ch->volume = desc[9];
        ch->pan = desc[0xB];
        ch->span = desc[0xC];
        ch->aux_flags = desc[6];
        ch->aux_a = desc[7];
        ch->aux_b = desc[8];
        ch->transpose_base = (s8)desc[0xD];
        ch->transpose = (s8)desc[0xD];
        ch->fine_tune = (s8)desc[0xE];
        ch->slot = desc[1];
        ch->desc = desc;
        ch->part_level = sasnd_channel_part_level(part, ch->flags);
        sasnd_channel_set_program(part, found);
        /* first entry of the slot whose bit 0 is set (0xFF = free) */
        for (j = 0; (u8)j < 4; j++) {
            if (g_sasnd_work->channel_map[part][desc[1]][(u8)j] & 1) {
                g_sasnd_work->channel_map[part][desc[1]][(u8)j] = found;
                break;
            }
        }
    }
}

/* Loads the SE arrangement of the message's part (command 0x37). */
/* @orig main 0x80065390 */
void sasnd_part_load_se_arrangement(void) {
    SasndWork* work = g_sasnd_work;
    u32 part = work->msg & 0xF;
    u8* tbld = work->banks[part].tbld;
    u8* songs = sasnd_tbld_table(tbld, SASND_TBLD_SONGS);
    SasndPart* p;

    if (read_be_u16(tbld + SASND_TBLD_SE_ARRANGEMENT) != 0) {
        sasnd_part_reset_channels((u8)part, 0);
        p = &g_sasnd_work->parts[part];
        p->se_arrangement = songs + read_be_u16(tbld + SASND_TBLD_SE_ARRANGEMENT);
        if (p->se_arrangement[1] != 0x80) {
            p->se_volume = p->se_arrangement[1];
        }
        sasnd_part_setup_channels((u8)part, p->se_arrangement);
    } else {
        work->parts[part].se_arrangement = NULL;
    }
}

/* Starts song data2 of the message's part (commands 0x19, 0x38 = `force` restart): new channels,
 * aux effects of the song. The same song again only resets the song channels' controllers. */
/* @orig main 0x80065528 */
void sasnd_part_load_song(u8 force) {
    SasndWork* work = g_sasnd_work;
    u32 part = work->msg & 0xF;
    u32 song_no = (work->msg >> 8) & 0xFF;
    u8* tbld = work->banks[part].tbld;
    u8* entry;
    u8* songs;
    u8* song;
    u32 count;
    u32 i;
    u32 j;

    if (tbld == NULL || (song_no == work->parts[part].song_no && force == 0)) {
        if (tbld == NULL) {
            return;
        }
        for (i = 0; (u8)i < SASND_SLOTS; i++) {
            for (j = 0; (u8)j < 4; j++) {
                u8 c = g_sasnd_work->channel_map[part][(u8)i][(u8)j];
                SasndChannel* ch;
                if (c == 0xFF) {
                    continue;
                }
                ch = &g_sasnd_work->channels[c];
                if (!(ch->flags & SASND_CH_SE)) {
                    ch->skip_silent = 0;
                    ch->pitch_bend = 0x40;
                    ch->sustain = 0;
                    ch->modulation = 0;
                    ch->breath = 0;
                    ch->unk_15 = 0;
                }
            }
        }
        return;
    }
    entry = tbld + SASND_TBLD_SONG_COUNT;
    songs = sasnd_tbld_table(tbld, SASND_TBLD_SONGS);
    count = read_be_u16(tbld + SASND_TBLD_SONG_COUNT) >> 8;
    if (song_no > count - 1) {
        return;
    }
    /* the song offsets follow the count and the SE arrangement's offset */
    for (i = 0; (u8)i <= song_no + 1; i++) {
        entry += 2;
    }
    if (read_be_u16(entry) == 0) {
        return;
    }
    song = songs + read_be_u16(entry);
    work->parts[part].song = song;
    g_sasnd_work->parts[part].song_no = (u8)song_no;
    if (song[1] != 0x80) {
        g_sasnd_work->parts[part].music_volume = song[1];
    }
    sasnd_part_reset_channels((u8)part, 1);
    sasnd_part_setup_channels((u8)part, song);
    sasnd_fx_setup(song[3], song[4]);
}

/* A bank was loaded into slot `part`: no song, default level, its SE arrangement set up. */
/* @orig main 0x800657F4 */
void sasnd_part_init(u8 part) {
    SasndWork* work = g_sasnd_work;
    u8* tbld = work->banks[part].tbld;
    u8* songs = sasnd_tbld_table(tbld, SASND_TBLD_SONGS);
    SasndPart* p = &work->parts[part];

    p->song_no = 0xFF;
    g_sasnd_work->parts[part].music_level = 0x7F;
    if (read_be_u16(tbld + SASND_TBLD_SE_ARRANGEMENT) != 0) {
        p = &g_sasnd_work->parts[part];
        p->se_arrangement = songs + read_be_u16(tbld + SASND_TBLD_SE_ARRANGEMENT);
        if (p->se_arrangement[1] != 0x80) {
            p->se_volume = p->se_arrangement[1];
        }
        sasnd_part_setup_channels(part, p->se_arrangement);
    } else {
        g_sasnd_work->parts[part].se_arrangement = NULL;
    }
}

/* Selects the heap the aux effects are checked against (-1: g_main_heap). */
/* @orig main 0x80065890 */
void sasnd_set_fx_heap(s32 heap) { g_sasnd_work->fx_heap = heap; }

/* Installs the function the driver calls when it reports an error (a SASND_ERR_* code or -3, and an
 * info word). sound_init and sound_restart install sound_sasnd_error; sasnd_reset clears it. */
/* @orig main 0x8006589C */
void sasnd_set_error_callback(SasndErrorCallback callback) { g_sasnd_work->error_callback = callback; }

/* Installs the function driver command SASND_CMD_CALLBACK (0x24) calls with the message's part and
 * data 2. sound_init and sound_restart install sound_sasnd_command; sasnd_reset clears it. */
/* @orig main 0x800658A8 */
void sasnd_set_command_callback(SasndCommandCallback callback) { g_sasnd_work->command_callback = callback; }

/* Queues an aux effect request (`command` 0xA4000000): the bank (value bits 8-14) and the effect
 * (bits 0-6). Returns the queue's result, -2 for another command. */
/* @orig main 0x800658B4 */
s32 sasnd_fx_request(s32 command, u32 value) {
    s32 result;

    if (command != (s32)0xA4000000) {
        return -2;
    }
    /* the original inlines the queue put (sasnd_queue_put) for both messages */
    result = sasnd_queue_put(0xA4700000 + (value & 0x7F00));
    if (result != 0) {
        return result;
    }
    return sasnd_queue_put(0xA4000000 + ((value & 0x7F) << 8));
}

/* Queues an event (64 entries; dropped when full). */
/* @orig main 0x80065A7C */
void sasnd_event_post(u32 event) {
    SasndWork* work = g_sasnd_work;

    if (work->event_count >= SASND_QUEUE_SIZE) {
        return;
    }
    work->event_queue[work->event_write] = event;
    work->event_write = (work->event_write + 1) & (SASND_QUEUE_SIZE - 1);
    work->event_count++;
}

/* ARQ callback of the loader. */
/* @orig main 0x80065AC4 */
void sasnd_arq_done(ARQRequest* request) {
    (void)request;
    s_arq_busy = 0;
}

/* ARQ callback that also frees the copied main-memory buffer (heap_alloc'ed from g_main_heap). */
/* @orig main 0x80065AD0 */
void sasnd_arq_done_free(ARQRequest* request) {
    if (request->source != 0) {
        heap_free(g_main_heap, (void*)request->source);
    }
    s_arq_busy = 0;
}

/* Splits the driver's main memory and ARAM into the 16 bank slots of each: `sizes` are the 32
 * big-endian slot sizes of a PACK header (16 main memory, 16 ARAM). Returns -1 when they do not fit. */
/* @orig main 0x80065B08 */
s32 sasnd_set_slot_sizes(const u8* sizes) {
    SasndWork* work;
    s32 result = 0;
    u32 total = 0;
    u32 size;
    u32 i;

    for (i = 0; i < 15; i++) {
        size = read_be_u32(sizes + i * 4);
        work = g_sasnd_work;
        total += size;
        work->main_slot_size[i] = size;
        /* port: compared as offsets from the first slot (the original compares addresses) */
        if ((u32)(work->main_slot_base[i] - work->main_slot_base[0]) + size > work->main_area_size) {
            result = -1;
            break;
        }
        work->main_slot_base[i + 1] = work->main_slot_base[i] + size;
    }
    if (result == 0) {
        size = read_be_u32(sizes + 15 * 4);
        total += size;
        g_sasnd_work->main_slot_size[15] = size;
        g_sasnd_work->main_free = g_sasnd_work->main_slot_base[0] + total;
        g_sasnd_work->main_free_size = g_sasnd_work->main_area_size - total;
        for (i = 0; i < 15; i++) {
            size = read_be_u32(sizes + (16 + i) * 4);
            work = g_sasnd_work;
            work->aram_slot_size[i] = size;
            if (work->aram_slot_base[i] + size > work->aram_slot_base[0] + work->aram_area_size) {
                result = -1;
                break;
            }
            work->aram_slot_base[i + 1] = work->aram_slot_base[i] + size;
        }
        if (result == 0) {
            g_sasnd_work->aram_slot_size[15] = read_be_u32(sizes + 31 * 4);
        }
    }
    if (result == 0) {
        g_sasnd_work->slots_ready = 1;
    }
    return result;
}

/* Unloads the bank of `slot`: stops its sound effects and channels, frees its memory slots.
 * Returns -1 for a bad slot, -2 when it is empty. */
/* @orig main 0x80065D70 */
s32 sasnd_bank_unload(u32 slot) {
    SasndWork* work;
    u32 i;

    if (slot >= SASND_BANKS) {
        return -1;
    }
    if (g_sasnd_work->banks[slot].id == SASND_BANK_FREE) {
        return -2;
    }
    sasnd_se_stop_bank(slot);
    sasnd_part_reset_channels((u8)slot, 0);
    sasnd_part_reset_channels((u8)slot, 1);
    work = g_sasnd_work;
    work->channels_used = (u8)(work->channels_used - work->banks[slot].channel_count);
    work->banks[slot].id = SASND_BANK_FREE;
    work->banks[slot].id_fx = 0xFF;
    work->banks[slot].id_se = 0xFF;
    work->banks[slot].channel_count = 0;
    for (i = 0; i < 16; i++) {
        work = g_sasnd_work;
        if (work->main_slot_base[i] == work->banks[slot].tbld) {
            work->main_slot_used[i] = 0;
            work->banks[slot].tbld = NULL;
        }
        if (work->aram_slot_base[i] == work->banks[slot].aram) {
            work->aram_slot_used[i] = 0;
            work->banks[slot].aram = 0;
        }
    }
    return 0;
}

/* Waits for the loader's ARQ copy. */
static void sasnd_arq_wait(void) {
    while (s_arq_busy != 0) {
        /* port: safe point - the ARQ callback runs as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
}

/* heap_alloc from g_main_heap with interrupts disabled. */
static u8* sasnd_alloc(u32 size) {
    BOOL level = OSDisableInterrupts();
    u8* p = (u8*)heap_alloc(g_main_heap, size);
    OSRestoreInterrupts(level);
    return p;
}

/* First free slot of `count` slots of size `size_class` (main memory or ARAM tables), -1 none. */
static s32 sasnd_find_slot(const u32* slot_size, const u8* slot_used, u32 size_class) {
    s32 i;

    for (i = 0; i < 16; i++) {
        if (slot_size[i] == size_class && slot_used[i] == 0) {
            return i;
        }
    }
    return -1;
}

/* Loads the bank in PACK file `path` from the disc into bank slot `slot` (TBLD into a main-memory
 * slot, PCMD through a buffer into an ARAM slot). Not called by the game. Returns 0 or a negative
 * error (-1 bad slot / no file, -2 bad file, -3 slot in use, -4 slot sizes, -5 too many channels,
 * -6 no main-memory slot, -7 no ARAM slot, -8 no buffer, -9 old version). */
/* @orig main 0x80065F34 */
s32 sasnd_bank_load_file(const char* path, u32 slot) {
    DVDFileInfo file;
    char message[0x400];
    SasndWork* work;
    u8* header;
    u8* tbld;
    u8* buffer;
    s32 result = 0;
    s32 position;
    s32 n;
    s32 index;
    u32 size;
    u32 chunk;
    u32 remaining;
    u32 aram;
    u8 channel_count;
    u32 id;
    BOOL level;
    s32 tries;

    if (slot >= SASND_BANKS) {
        return -1;
    }
    if (g_sasnd_work->banks[slot].id != SASND_BANK_FREE) {
        return -3;
    }
    if (!DVDOpen(path, &file)) {
        sprintf(message, "Cannot open %s", path);
        return -1;
    }
    header = sasnd_alloc(0x20);
    position = DVDReadPrio(&file, header, 0x20, 0, 2);
    DCInvalidateRange(header, (u32)position);
    if (read_be_u32(header) != 0x67636178u /* "gcax" */) {
        result = -2;
        goto done;
    }
    if (read_be_u32(header + 4) == 0x4454504Bu /* "DTPK" */) {
        if (read_be_u32(header + 8) >= 0x02280000u) {
            if (g_sasnd_work->slots_ready == 0) {
                heap_free(g_main_heap, header);
                header = sasnd_alloc(0x80);
                n = DVDReadPrio(&file, header, 0x80, position, 2);
                position += n;
                DCInvalidateRange(header, (u32)n);
                if (sasnd_set_slot_sizes(header) != 0) {
                    result = -4;
                }
            } else {
                position += 0x80;
            }
        } else {
            result = -9;
        }
    } else {
        result = -2;
    }

    /* TBLD chunk header and first data words */
    heap_free(g_main_heap, header);
    header = sasnd_alloc(0x40);
    n = DVDReadPrio(&file, header, 0x40, position, 2);
    position += 0x20;
    DCInvalidateRange(header, (u32)n);
    if (read_be_u32(header + 4) == 0x54424C44u /* "TBLD" */ && result == 0) {
        work = g_sasnd_work;
        channel_count = header[0x20 + SASND_TBLD_CHANNELS];
        size = read_be_u32(header + 0xC);
        id = read_be_u32(header + 0x20 + SASND_TBLD_ID);
        if (work->channels_used + channel_count > SASND_CHANNELS) {
            result = -5;
        } else {
            index = sasnd_find_slot(work->main_slot_size, work->main_slot_used,
                                    read_be_u32(header + 0x20 + SASND_TBLD_SIZE_CLASS));
            if (index < 0) {
                result = -6;
            } else {
                tbld = work->main_slot_base[index];
                n = DVDReadPrio(&file, tbld, (s32)size, position, 2);
                position += n;
                DCInvalidateRange(tbld, (u32)n);
                g_sasnd_work->main_slot_used[index] = 1;
                g_sasnd_work->banks[slot].tbld = tbld;
                g_sasnd_work->banks[slot].channel_count = channel_count;
                g_sasnd_work->banks[slot].id = id;
                g_sasnd_work->banks[slot].id_se = header[0x20 + SASND_TBLD_SE_ID];
                g_sasnd_work->banks[slot].id_fx = header[0x20 + SASND_TBLD_FX_ID];
                g_sasnd_work->unk_478 = read_be_u32(header + 0x30);
                g_sasnd_work->unk_47C = read_be_u32(header + 0x34);
                g_sasnd_work->channels_used = (u8)(g_sasnd_work->channels_used + channel_count);
                sasnd_part_init((u8)slot);
            }
        }
    }
    if (result != 0) {
        goto done;
    }

    /* PCMD chunk header, then the data to ARAM */
    heap_free(g_main_heap, header);
    header = sasnd_alloc(0x40);
    n = DVDReadPrio(&file, header, 0x40, position, 2);
    position += 0x20;
    DCInvalidateRange(header, (u32)n);
    if (read_be_u32(header + 4) != 0x50434D44u /* "PCMD" */) {
        sasnd_bank_unload(slot);
        result = -2;
        goto done;
    }
    work = g_sasnd_work;
    size = read_be_u32(header + 0xC);
    index = sasnd_find_slot(work->aram_slot_size, work->aram_slot_used, read_be_u32(header + 0x20));
    if (index < 0) {
        sasnd_bank_unload(slot);
        result = -7;
        goto done;
    }
    work->aram_slot_used[index] = 1;
    g_sasnd_work->banks[slot].aram = g_sasnd_work->aram_slot_base[index];
    if (size == 0) {
        goto done;
    }
    buffer = sasnd_alloc(size);
    if (buffer != NULL) {
        /* all at once */
        n = DVDReadPrio(&file, buffer, (s32)size, position, 2);
        DCInvalidateRange(buffer, (u32)n);
        s_arq_busy = 1;
        ARQPostRequest(&s_arq_load_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buffer,
                       g_sasnd_work->aram_slot_base[index], size, sasnd_arq_done_free);
        sasnd_arq_wait();
        goto done;
    }
    remaining = size;
    if (size >= 0x20000) {
        /* the largest buffer of 80 KB down to 4 KB that can be had */
        level = OSDisableInterrupts();
        chunk = 0x14000;
        tries = 20;
        do {
            size = chunk;
            buffer = (u8*)heap_alloc(g_main_heap, chunk);
            if (buffer != NULL) {
                break;
            }
            chunk -= 0x1000;
        } while (--tries != 0);
        OSRestoreInterrupts(level);
    } else {
        buffer = NULL;
    }
    if (buffer != NULL) {
        u8* first = buffer;
        aram = g_sasnd_work->aram_slot_base[index];
        while ((s32)(remaining - size) > 0) {
            n = DVDReadPrio(&file, buffer, (s32)size, position, 2);
            position += n;
            remaining -= (u32)n;
            DCInvalidateRange(buffer, (u32)n);
            s_arq_busy = 1;
            ARQPostRequest(&s_arq_load_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buffer, aram,
                           size, sasnd_arq_done);
            sasnd_arq_wait();
            aram += (u32)n;
        }
        if ((s32)remaining < 0) {
            goto done;
        }
        n = DVDReadPrio(&file, buffer, (s32)remaining, position, 2);
        DCInvalidateRange(buffer, (u32)n);
        s_arq_busy = 1;
        ARQPostRequest(&s_arq_load_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)first, aram,
                       remaining, sasnd_arq_done_free);
        sasnd_arq_wait();
        goto done;
    }
    /* no buffer: through the free main memory after the bank slots */
    size = g_sasnd_work->main_free_size;
    if (size == 0) {
        sasnd_bank_unload(slot);
        result = -8;
        goto done;
    }
    buffer = g_sasnd_work->main_free;
    aram = g_sasnd_work->aram_slot_base[index];
    chunk = size;
    while ((s32)(remaining - size) >= 0) {
        n = DVDReadPrio(&file, buffer, (s32)chunk, position, 2);
        position += n;
        remaining -= (u32)n;
        DCInvalidateRange(buffer, (u32)n);
        s_arq_busy = 1;
        ARQPostRequest(&s_arq_load_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buffer, aram, size,
                       sasnd_arq_done);
        sasnd_arq_wait();
        aram += (u32)n;
    }
    if (remaining == 0) {
        goto done;
    }
    n = DVDReadPrio(&file, buffer, (s32)remaining, position, 2);
    DCInvalidateRange(buffer, (u32)n);
    s_arq_busy = 1;
    ARQPostRequest(&s_arq_load_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buffer, aram, remaining,
                   sasnd_arq_done);
    sasnd_arq_wait();

done:
    heap_free(g_main_heap, header);
    DVDClose(&file);
    return result;
}

/* Loads a bank from a PACK file held in memory into bank slot `slot`: the TBLD data is copied into
 * a main-memory slot of its size class, the PCMD data into an ARAM slot with one ARQ request.
 * Returns 0 or a negative error (see sasnd_bank_load_file). */
/* @orig main 0x80066C14 */
s32 sasnd_bank_load(const u8* pack, u32 slot) {
    SasndWork* work;
    const u8* chunk;
    u8* tbld;
    s32 result = 0;
    u32 offset;
    u32 size;
    s32 index;
    u8 channel_count;

    if (slot >= SASND_BANKS) {
        return -1;
    }
    work = g_sasnd_work;
    if (work->banks[slot].id != SASND_BANK_FREE) {
        return -3;
    }
    if (read_be_u32(pack) != 0x67636178u /* "gcax" */) {
        return -2;
    }
    offset = 0x20;
    if (read_be_u32(pack + 4) == 0x4454504Bu /* "DTPK" */) {
        if (read_be_u32(pack + 8) >= 0x02280000u) {
            if (work->slots_ready == 0) {
                offset = 0xA0;
                if (sasnd_set_slot_sizes(pack + 0x20) != 0) {
                    result = -4;
                }
            } else {
                offset = 0xA0;
            }
        } else {
            result = -9;
        }
    } else {
        result = -2;
    }

    /* TBLD chunk at 0xA0, its data at 0xC0 */
    offset += 0x20;
    if (read_be_u32(pack + 0xA4) == 0x54424C44u /* "TBLD" */ && result == 0) {
        work = g_sasnd_work;
        channel_count = pack[0xC0 + SASND_TBLD_CHANNELS];
        size = read_be_u32(pack + 0xAC);
        if (work->channels_used + channel_count > SASND_CHANNELS) {
            result = -5;
        } else {
            index = sasnd_find_slot(work->main_slot_size, work->main_slot_used,
                                    read_be_u32(pack + 0xC0 + SASND_TBLD_SIZE_CLASS));
            if (index < 0) {
                result = -6;
            } else {
                tbld = work->main_slot_base[index];
                memcpy(tbld, pack + offset, size);
                offset += size;
                g_sasnd_work->main_slot_used[index] = 1;
                g_sasnd_work->banks[slot].tbld = tbld;
                g_sasnd_work->banks[slot].channel_count = channel_count;
                g_sasnd_work->banks[slot].id = read_be_u32(pack + 0xC0 + SASND_TBLD_ID);
                g_sasnd_work->banks[slot].id_se = pack[0xC0 + SASND_TBLD_SE_ID];
                g_sasnd_work->banks[slot].id_fx = pack[0xC0 + SASND_TBLD_FX_ID];
                g_sasnd_work->unk_478 = read_be_u32(pack + 0xD0);
                g_sasnd_work->unk_47C = read_be_u32(pack + 0xD4);
                g_sasnd_work->channels_used = (u8)(g_sasnd_work->channels_used + channel_count);
                sasnd_part_init((u8)slot);
            }
        }
    }
    if (result != 0) {
        return result;
    }

    /* PCMD chunk: its data to an ARAM slot */
    chunk = pack + offset;
    if (read_be_u32(chunk + 4) != 0x50434D44u /* "PCMD" */) {
        sasnd_bank_unload(slot);
        return -2;
    }
    work = g_sasnd_work;
    size = read_be_u32(chunk + 0xC);
    index = sasnd_find_slot(work->aram_slot_size, work->aram_slot_used, read_be_u32(chunk + 0x20));
    if (index < 0) {
        sasnd_bank_unload(slot);
        return -7;
    }
    work->aram_slot_used[index] = 1;
    g_sasnd_work->banks[slot].aram = g_sasnd_work->aram_slot_base[index];
    if (size != 0) {
        s_arq_busy = 1;
        ARQPostRequest(&s_arq_load_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)(chunk + 0x20),
                       g_sasnd_work->aram_slot_base[index], size, sasnd_arq_done);
        sasnd_arq_wait();
    }
    return 0;
}

/* ---- engine part 2: message queue, update, sequencer, init (0x800672E4-0x8006A3DB) ------------ */

/* The driver state g_sasnd_work points at. */
static SasndWork s_sasnd_work;

/* Interrupt state saved by sasnd_queue_put. */
static BOOL s_queue_level;

/* ARQ request of sasnd_init's copies to ARAM. */
static ARQRequest s_arq_init_request;

/* The driver's version text (main.dol 0x80092BD8). */
static const char* const s_sasnd_version = "\nsasnd Ver 1.13h Build:Jul  1 2003 21:06:15\n";

/* g_sasnd_synth_waves (main.dol 0x80092D40): see sasnd.h. port: silence is the fallback
 * when the application could not read the waves from the user's sys/main.dol. */
static const u8 s_synth_waves_silence[SASND_SYNTH_WAVES_SIZE] = {0};
const void* g_sasnd_synth_waves = s_synth_waves_silence;

/* Per-update level steps of the sequencer fades (commands 0xA009 and
 * 0xA00A, by data 2): about 0x800000 / (200 + 100 * i). */
static const u16 s_seq_fade_steps[128] = {
    41943, 27962, 20971, 16777, 13981, 11983, 10485, 9320, 8388, 7626, 6990, 6452, 5991, 5592, 5242, 4934,
    4660,  4415,  4194,  3994,  3813,  3647,  3495,  3355, 3226, 3106, 2995, 2892, 2796, 2706, 2621, 2542,
    2467,  2396,  2330,  2264,  2207,  2150,  2097,  2030, 1997, 1950, 1906, 1864, 1823, 1784, 1747, 1711,
    1677,  1644,  1613,  1582,  1553,  1525,  1497,  1471, 1446, 1421, 1398, 1375, 1353, 1331, 1310, 1290,
    1271,  1252,  1233,  1215,  1198,  1181,  1165,  1149, 1133, 1118, 1103, 1089, 1075, 1061, 1048, 1035,
    1023,  1010,  998,   986,   975,   964,   953,   942,  932,  921,  911,  902,  892,  883,  873,  864,
    855,   847,   838,   830,   822,   814,   806,   798,  791,  783,  776,  769,  762,  755,  748,  742,
    735,   729,   723,   716,   710,   704,   699,   693,  687,  682,  676,  671,  665,  660,  655,  650,
};

/* Where a new list sequence starts reading: an 0xFF event byte, so the first
 * update reads the first list entry. */
static u8 s_seq_end[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00};

#define SASND_LEVEL_MAX 0x7F0000 /* SasndTrack.level, 16.16 */

#ifndef SASND_FIX16
/* `x` << 16 as a 16.16 value (the AXART articulators' units). */
#define SASND_FIX16(x) ((s32)((u32)(s32)(x) << 16))
#endif

static void sasnd_ext_reset(void);

/* A part's music volume (command 0xA0040000) or SE volume (0xA0100000); -0x80 for an invalid part or
 * command. */
/* @orig main 0x800672E4 */
s32 sasnd_get_part_volume(u32 part, s32 command) {
    if (part >= SASND_PARTS) {
        return -0x80;
    }
    if (command == (s32)0xA0100000) {
        return g_sasnd_work->parts[part].se_volume;
    }
    if (command == (s32)0xA0040000) {
        return g_sasnd_work->parts[part].music_volume;
    }
    return -0x80;
}

/* Queues a control change (or command 0xA011) for MIDI channel `channel` (1..16) of `part` (bit 4: all
 * parts) with the 7-bit `value` (pans and command 0xA011: centred on 0). Returns sasnd_queue_put's
 * result, -2 for an unknown command. */
/* @orig main 0x80067344 */
s32 sasnd_send_control(u32 part, u32 channel, s32 command, s32 value) {
    u32 msg = ((((channel - 1) & 0xF) << 24) + (u32)command) + (part & 0x1F);

    if (command != 0) {
        switch ((u32)command) {
            case 0xB0070000:
            case 0xB00D0000:
            case 0xB00E0000:
            case 0xB0270000:
            case 0xB02D0000:
            case 0xB02E0000:
                msg += ((u32)value & 0x7F) << 8;
                break;
            case 0xA0110000:
            case 0xB00A0000:
            case 0xB02A0000:
                msg += ((u32)(value + 0x40) & 0x7F) << 8;
                break;
            case 0xB0780000:
                break;
            default:
                return -2;
        }
    }
    /* the original inlines sasnd_queue_put */
    return sasnd_queue_put(msg);
}

/* Queues a driver command (0xA0xx0000) for `part` (bit 4: all parts). Commands 0xA031 / 0xA034 /
 * 0xA040 also store the next master / part music / part SE volume (0.1 dB) that the command makes
 * current. Returns sasnd_queue_put's result, -2 for an unknown command. */
/* @orig main 0x800674FC */
s32 sasnd_send_command(u32 part, s32 command, s32 value) {
    u32 msg = (part & 0x1F) + (u32)command;
    s32 i;

    if ((command & 0x00FF0000) != 0) {
        switch ((u32)command) {
            case SASND_COMMAND(SASND_CMD_MASTER_LEVEL):
            case SASND_COMMAND(SASND_CMD_MUSIC_VOLUME):
            case SASND_COMMAND(SASND_CMD_SEQ_FADE_IN):
            case SASND_COMMAND(SASND_CMD_SEQ_FADE_OUT):
            case SASND_COMMAND(SASND_CMD_SE_VOLUME):
            case SASND_COMMAND(SASND_CMD_SONG):
            case SASND_COMMAND(SASND_CMD_MUSIC_LEVEL):
                msg += ((u32)value & 0x7F) << 8;
                break;
            case SASND_COMMAND(SASND_CMD_PAUSE):
            case SASND_COMMAND(SASND_CMD_RESUME):
                break;
            case SASND_COMMAND(SASND_CMD_MUSIC_OFFSET):
            case SASND_COMMAND(SASND_CMD_TRANSPOSE):
            case SASND_COMMAND(SASND_CMD_SE_OFFSET):
                msg += ((u32)((s16)value + 0x40) & 0x7F) << 8;
                break;
            case SASND_COMMAND(SASND_CMD_SKIP_SILENT):
            case SASND_COMMAND(SASND_CMD_KEY_ALWAYS):
                msg += ((u32)((s16)value - 1) & 0xF) << 8;
                break;
            case SASND_COMMAND(SASND_CMD_MASTER_DB):
                g_sasnd_work->master_volume_next = (s16)value;
                break;
            case SASND_COMMAND(SASND_CMD_PART_MUSIC_DB):
                if ((part & 0xFFFF) & SASND_MSG_ALL_PARTS) {
                    for (i = 0; i < SASND_PARTS; i++) {
                        g_sasnd_work->part_music_volume_next[i] = (s16)value;
                    }
                } else {
                    g_sasnd_work->part_music_volume_next[part & 0xFFFF] = (s16)value;
                }
                break;
            case SASND_COMMAND(SASND_CMD_PART_SE_DB):
                if ((part & 0xFFFF) & SASND_MSG_ALL_PARTS) {
                    for (i = 0; i < SASND_PARTS; i++) {
                        g_sasnd_work->part_se_volume_next[i] = (s16)value;
                    }
                } else {
                    g_sasnd_work->part_se_volume_next[part & 0xFFFF] = (s16)value;
                }
                break;
            default:
                return -2;
        }
    }
    /* the original inlines sasnd_queue_put */
    return sasnd_queue_put(msg);
}

/* Queues a message from the game for the next update (64 entries). Returns 0, -1 (queue full), -2 (bit
 * 31 clear: not a message) or -3 (called while another put runs). */
/* @orig main 0x80067898 */
s32 sasnd_queue_put(u32 msg) {
    s32 result = 0;
    SasndWork* work;

    if (g_sasnd_work->msg_lock != 0) {
        return -3;
    }
    g_sasnd_work->msg_lock = -1;
    if (!(msg & 0x80000000u)) {
        result = -2;
    } else {
        s_queue_level = OSDisableInterrupts();
        work = g_sasnd_work;
        if (work->msg_count < SASND_QUEUE_SIZE && work->msg_queue[work->msg_write] == 0) {
            work->msg_queue[work->msg_write] = msg;
            g_sasnd_work->msg_write = (g_sasnd_work->msg_write + 1) & (SASND_QUEUE_SIZE - 1);
            g_sasnd_work->msg_count++;
        } else {
            result = -1;
        }
        OSRestoreInterrupts(s_queue_level);
    }
    g_sasnd_work->msg_lock = 0;
    return result;
}

/* The driver's update, called by the game's AX frame callback: advances the sequencer clock by the
 * milliseconds since the last update, frees the voices that ended (SE voices fade over their release
 * time), starts decay / ends release envelopes, moves up to msgs_per_update game messages to the event queue
 * (0xA0 driver commands and 0xA8..0xAC sequence starts also run at once), executes the events and
 * runs the sequencer. */
/* @orig main 0x80067974 */
void sasnd_update(void) {
    OSTick tick;
    u32 ms;
    u8 i;
    u8 count;
    SasndTrack* t;
    SasndVoice* v;
    SasndTone* tone;
    s32 input;
    u32 msg;
    u32 status;
    SasndWork* work;

    if (g_sasnd_work->update_ready != 1) {
        return;
    }
    g_sasnd_work->update_ready = 0;
    tick = OSGetTick();
    ms = (u32)floor((f32)(0.5 + (f64)(f32)OSTicksToMicroseconds(tick - g_sasnd_work->last_tick) / 1000.0));
    g_sasnd_work->update_ms = ms;
    if (ms != 0) {
        for (i = 0; i < SASND_TRACKS; i++) {
            t = &g_sasnd_work->tracks[i];
            if (t->flags != 0 && !(t->flags & SASND_TRACK_PAUSED)) {
                t->time = (s32)((u32)t->time - (u32)t->tempo * ms);
            }
        }
    }
    g_sasnd_work->last_tick = tick;

    for (i = 0; i < SASND_VOICES; i++) {
        v = &g_sasnd_work->voices[i];
        if (v->state == SASND_VOICE_FREE) {
            continue;
        }
        if (v->vpb->pb.state == AX_PB_STATE_STOP) {
            /* the AX voice ended */
            if (v->state != SASND_VOICE_EXT || v->key_state != SASND_KEY_NONE) {
                sasnd_voice_free(i);
            }
        } else if (v->key_state == SASND_KEY_RELEASED) {
            if (v->state == SASND_VOICE_SE) {
                /* released SE voice: fades out over its release time */
                input = MIXGetInput(v->vpb);
                if (v->release_time == 0 || input <= -450) {
                    sasnd_voice_free(i);
                } else {
                    v->release_time--;
                    MIXSetInput(v->vpb, input + v->release_step);
                }
            } else if (v->release_time == SASND_ENV_RELEASE && v->volume_env.attenuation == SASND_FIX16(-960)) {
                /* the release envelope reached -96 dB */
                sasnd_voice_free(i);
            }
        } else if (v->key_state == SASND_KEY_HELD) {
            if (v->release_time == SASND_ENV_ATTACK && v->volume_env.attenuation == 0) {
                /* the attack is done: decay to the sustain level */
                tone = v->tone;
                v->volume_env.delta = SASND_FIX16(read_be_s16(tone->decay_rate));
                v->volume_env.target = SASND_FIX16(read_be_s16(tone->sustain_level));
                v->release_time = SASND_ENV_DECAY;
            }
        }
    }

    count = g_sasnd_work->msgs_per_update;
    if (g_sasnd_work->msg_count != 0) {
        do {
            work = g_sasnd_work;
            msg = work->msg_queue[work->msg_read];
            status = msg >> 24;
            /* the original inlines sasnd_event_post */
            if (status == 0xA0) {
                sasnd_event_post(msg | SASND_MSG_NO_FORWARD);
                sasnd_seq_command(msg | SASND_MSG_NO_FORWARD);
            } else if (status < 0xA8) {
                sasnd_event_post(msg);
            } else if (status < 0xAD) {
                sasnd_seq_command(msg);
            } else {
                sasnd_event_post(msg);
            }
            g_sasnd_work->msg_queue[g_sasnd_work->msg_read] = 0;
            g_sasnd_work->msg_read = (g_sasnd_work->msg_read + 1) & (SASND_QUEUE_SIZE - 1);
            g_sasnd_work->msg_count--;
            count--;
        } while (g_sasnd_work->msg_count != 0 && count != 0);
    }

    if (g_sasnd_work->event_count != 0) {
        do {
            sasnd_execute_message(g_sasnd_work->event_queue[g_sasnd_work->event_read]);
            g_sasnd_work->event_queue[g_sasnd_work->event_read] = 0;
            g_sasnd_work->event_read = (g_sasnd_work->event_read + 1) & (SASND_QUEUE_SIZE - 1);
            g_sasnd_work->event_count--;
        } while (g_sasnd_work->event_count != 0);
    }
    sasnd_seq_update();
    g_sasnd_work->update_count++;
    g_sasnd_work->update_ready = 1;
}

/* Shuts the driver down: stops every voice and sound effect, frees its memory (when sasnd_init
 * allocated it) and the aux effects. Returns 0, or the size ARFree reports when it differs from the
 * driver's ARAM size (sasnd_init stores the size less 0x21E0, so this is what happens). */
/* @orig main 0x80067DE4 */
s32 sasnd_quit(void) {
    u32 size;
    char text[1024];

    g_sasnd_work->msg = 0xA0000110;
    sasnd_voices_stop(0xA0000100);
    sasnd_se_stop_all();
    sasnd_ext_control(0x10, (s32)0xA0000500, 0);
    if (g_sasnd_work->external_memory == 0) {
        heap_free(g_main_heap, g_sasnd_work->main_area);
        ARFree(&size);
        if (g_sasnd_work->aram_area_size != size) {
            sprintf(text, "Not Sound Allocation Size %d", (s32)size);
            return (s32)size;
        }
    }
    sasnd_fx_a_shutdown(g_sasnd_work->fx_type[0]);
    AXRegisterAuxACallback(NULL, NULL);
    sasnd_fx_b_shutdown(g_sasnd_work->fx_type[1]);
    AXRegisterAuxBCallback(NULL, NULL);
    return 0;
}

/* Resets the whole driver state (queues, voices, channels, banks, parts, slots, tracks, levels). */
/* @orig main 0x80067F68 */
static void sasnd_reset(void) {
    u32 i;
    u32 j;
    SasndWork* work;

    /* Empty message and event queues, counters and update state; master level full (0x7F),
     * stereo output, 0x40 game messages per update. */
    g_sasnd_work->event_count = 0;
    g_sasnd_work->msg_count = 0;
    g_sasnd_work->event_read = 0;
    g_sasnd_work->msg_write = 0;
    g_sasnd_work->msg = 0;
    g_sasnd_work->event_write = 0;
    g_sasnd_work->voice_serial = 1;
    g_sasnd_work->update_ready = 1;
    g_sasnd_work->msg_read = 0;
    g_sasnd_work->seq_fade_step = 0;
    g_sasnd_work->update_count = 0;
    g_sasnd_work->slots_ready = 0;
    g_sasnd_work->channels_used = 0;
    g_sasnd_work->master_level = 0x7F;
    g_sasnd_work->stereo = 1;
    g_sasnd_work->output_mode = SASND_OUTPUT_STEREO;
    g_sasnd_work->msgs_per_update = 0x40;
    g_sasnd_work->msg_lock = 0;
    /* No aux effects and no callbacks; fx_heap HEAP_NONE: the aux effects check g_main_heap. */
    g_sasnd_work->fx_type[0] = SASND_FX_NONE;
    g_sasnd_work->fx_type[1] = SASND_FX_NONE;
    g_sasnd_work->fx_bank = 0xFF;
    g_sasnd_work->fx_index = 0xFF;
    g_sasnd_work->rejected_msg = 0;
    g_sasnd_work->unk_465 = 0;
    g_sasnd_work->command_callback = NULL;
    g_sasnd_work->error_callback = NULL;
    g_sasnd_work->fx_heap = HEAP_NONE;
    for (i = 0; i < SASND_QUEUE_SIZE; i++) {
        g_sasnd_work->msg_queue[i] = 0;
        g_sasnd_work->event_queue[i] = 0;
    }
    for (i = 0; i < SASND_VOICES; i++) {
        SasndVoice* v = &g_sasnd_work->voices[i];

        v->state = SASND_VOICE_FREE;
        v->tone = NULL;
        v->layer = NULL;
        v->vpb = NULL;
        v->key_state = SASND_KEY_NONE;
        v->pair[0] = 0xFF;
        v->pair[1] = 0xFF;
    }
    /* Channels: unused, pitch bend centred (0x40), no sustain, modulation or breath. */
    for (i = 0; i < SASND_CHANNELS; i++) {
        SasndChannel* ch = &g_sasnd_work->channels[i];

        ch->used = 0;
        ch->skip_silent = 0;
        ch->pitch_bend = 0x40;
        ch->sustain = 0;
        ch->modulation = 0;
        ch->breath = 0;
        ch->unk_15 = 0;
    }
    /* Per index: bank slot free, the part's song none, volumes full (0x7F), offsets centred (0x40),
     * main memory and ARAM slots unused, the part's channel map empty. */
    for (i = 0; i < SASND_BANKS; i++) {
        work = g_sasnd_work;
        work->banks[i].id = SASND_BANK_FREE;
        work->banks[i].tbld = NULL;
        work->banks[i].id_se = 0xFF;
        work->banks[i].id_fx = 0xFF;
        work->parts[i].song_no = 0xFF;
        work->parts[i].music_volume = 0x7F;
        work->parts[i].se_volume = 0x7F;
        work->parts[i].music_offset = 0x40;
        work->parts[i].se_offset = 0x40;
        work->main_slot_used[i] = 0;
        work->main_slot_base[i] = NULL;
        work->main_slot_size[i] = 0;
        work->aram_slot_used[i] = 0;
        work->aram_slot_base[i] = 0;
        work->aram_slot_size[i] = 0;
        for (j = 0; j < SASND_SLOTS; j++) {
            work->channel_map[i][j][0] = 0xFF;
            work->channel_map[i][j][1] = 0xFF;
            work->channel_map[i][j][2] = 0xFF;
            work->channel_map[i][j][3] = 0xFF;
        }
    }
    for (i = 0; i < SASND_TRACKS; i++) {
        g_sasnd_work->tracks[i].flags = 0;
    }
    /* Master, part and SE slot volumes at 0 dB (they count 0.1 dB). */
    g_sasnd_work->master_volume = 0;
    g_sasnd_work->master_volume_next = 0;
    for (i = 0; i < SASND_PARTS; i++) {
        g_sasnd_work->ext_part_volume[i] = 0;
        g_sasnd_work->part_music_volume[i] = 0;
        g_sasnd_work->part_se_volume[i] = 0;
        g_sasnd_work->part_music_volume_next[i] = 0;
        g_sasnd_work->part_se_volume_next[i] = 0;
    }
    for (i = 0; i < SASND_SLOTS; i++) {
        g_sasnd_work->se_slot_volume[i] = 0;
        g_sasnd_work->unk_5A94[i] = 0;
        g_sasnd_work->se_slot_volume_next[i] = 0;
    }
    sasnd_ext_reset();
}

/* Starts the driver. With `external` the caller gives the main memory (main_area, main_size bytes)
 * and ARAM (aram_area, aram_size bytes) areas, otherwise the driver allocates them (g_main_heap,
 * ARAlloc). The first 0x100 bytes of ARAM are cleared (the loop target of one-shot waves), the
 * synthetic waveforms follow, the bank slots start at +0x21E0. Returns 0, -1 / -2 (size 0), -3 / -4
 * (external area missing). */
/* @orig main 0x80068BFC */
s32 sasnd_init(u32 external, u32 main_size, u32 aram_size, u8* main_area, u32 aram_area) {
    BOOL level;
    u8* buffer;

    (void)s_sasnd_version; /* the original loads the version string pointer and does not use it */
    s_queue_level = 0;
    s_arq_busy = 0;
    g_sasnd_work = &s_sasnd_work;
    sasnd_reset();
    sasnd_se_init();
    if (main_size == 0) {
        return -1;
    }
    if (aram_size == 0) {
        return -2;
    }
    g_sasnd_work->main_area_size = main_size;
    g_sasnd_work->aram_area_size = aram_size - 0x21E0;
    g_sasnd_work->external_memory = external;
    if (external != 0) {
        if (main_area == NULL) {
            return -3;
        }
        if (aram_area == 0) {
            return -4;
        }
        g_sasnd_work->aram_area = aram_area;
        g_sasnd_work->aram_silence = g_sasnd_work->aram_area;
        g_sasnd_work->main_area = main_area;
    } else {
        g_sasnd_work->aram_area = ARAlloc(aram_size);
        g_sasnd_work->aram_silence = g_sasnd_work->aram_area;
        level = OSDisableInterrupts();
        g_sasnd_work->main_area = (u8*)heap_alloc(g_main_heap, main_size);
        OSRestoreInterrupts(level);
    }

    level = OSDisableInterrupts();
    buffer = (u8*)heap_alloc(g_main_heap, 0x100);
    OSRestoreInterrupts(level);
    memset(buffer, 0, 0x100);
    s_arq_busy = 1;
    ARQPostRequest(&s_arq_init_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buffer,
                   g_sasnd_work->aram_silence, 0x100, sasnd_arq_done_free);
    sasnd_arq_wait();
    s_arq_busy = 1;
    ARQPostRequest(&s_arq_init_request, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)g_sasnd_synth_waves,
                   g_sasnd_work->aram_silence + 0x100, SASND_SYNTH_WAVES_SIZE, sasnd_arq_done);
    sasnd_arq_wait();

    g_sasnd_work->aram_slot_base[0] = g_sasnd_work->aram_silence + 0x21E0;
    g_sasnd_work->aram_synth = g_sasnd_work->aram_silence + 0x100;
    g_sasnd_work->main_slot_base[0] = g_sasnd_work->main_area;
    AXRegisterAuxACallback(NULL, NULL);
    AXRegisterAuxBCallback(NULL, NULL);
    return 0;
}

/* The sequencer: fades the track levels, then plays the events that are due. */
/* @orig main 0x80068EB4 */
void sasnd_seq_update(void) {
    u8 i;
    SasndTrack* t;
    const u8* p;
    const u8* q;
    u32 entry;
    u32 op;
    u32 value;
    u32 msg;
    u32 more;
    u32 delta;
    u8 status;
    u8 first;
    u8 data;
    u8 flags;

    for (i = 0; i < SASND_TRACKS; i++) {
        t = &g_sasnd_work->tracks[i];
        if (t->flags == 0) {
            continue;
        }
        if (t->flags & SASND_TRACK_FADING) {
            t->level += t->level_step;
            if (t->level < 0) {
                t->level = 0;
            } else if (t->level > SASND_LEVEL_MAX) {
                t->level = SASND_LEVEL_MAX;
            }
        }
        if (t->flags & SASND_TRACK_FADING) {
            t->level &= SASND_LEVEL_MAX;
            if (t->level != t->level_prev) {
                t->level_prev = t->level;
                /* command 0x1C; the original shifts the 16.16 level left by 8, so the level lands in the
                 * status byte, not in data 2 */
                sasnd_event_post(((u32)t->level << 8) | 0xA01C0000u | t->part);
                if (t->level == 0) {
                    sasnd_event_post(0xA0001200u | t->part);
                    t->flags = 0; /* the events of this update still play */
                } else if (t->level == SASND_LEVEL_MAX) {
                    t->flags &= ~(SASND_TRACK_FADING | SASND_TRACK_FADE_OUT);
                }
            }
        }
        if ((t->time >> 16) > 0) {
            continue;
        }

        p = t->pos;
    events:
        q = p;
        if (*p == 0xFF) {
            /* end of the events: the next list entry */
            p = t->list;
            if (p == NULL) {
                t->flags = 0;
                continue;
            }
        list:
            entry = read_be_u32(p);
            p += 4;
            op = entry >> 24;
            value = entry & 0xFFFFFF;
            if (op == 0x00) {
                t->list = p;
                p = t->base + value;
                goto events;
            }
            if (op == 0x80) {
                sasnd_event_post(((value << 8) | t->part) | 0x80);
                flags = t->flags;
                if (flags & (SASND_TRACK_START_OFF | SASND_TRACK_START_ON)) {
                    if (flags & SASND_TRACK_START_OFF) {
                        t->flags = flags & ~(SASND_TRACK_START_OFF | SASND_TRACK_FADING);
                        msg = 0xA01C0000u;
                    } else {
                        t->flags = flags & ~SASND_TRACK_START_ON;
                        msg = 0xA01C7F00u;
                    }
                    sasnd_event_post(msg | t->part);
                }
                goto list;
            }
            p = t->base + value;
            if (op == 0x90) {
                goto list;
            }
            if (value == 0) {
                t->flags = 0;
                continue;
            }
            t->list = NULL;
            goto events;
        }

        /* an event: status byte or running status, then its data */
        if (*p & 0x80) {
            t->status = *p;
            q = p + 1;
            status = *p;
        } else {
            status = t->status;
        }
        first = *q++;
        msg = ((u32)(first & 0x7F) << 16) | ((u32)status << 24);
        more = first & 0x80;
        switch (status & 0xF0) {
            case 0x90:
            case 0xA0:
            case 0xB0:
            case 0xF0:
                data = *q++;
                msg |= (u32)(data & 0x7F) << 8;
                more = data & 0x80;
                break;
            case 0xE0:
                /* pitch bend: one byte, as data 2 */
                msg = (msg & 0xFF00FFFFu) | ((u32)(first & 0x7F) << 8);
                break;
            case 0xD0:
                if (t->type & SASND_SEQ_DIRECT) {
                    /* becomes a note-on with two more bytes */
                    data = q[1];
                    msg &= ~0x40000000u;
                    more = data & 0x80;
                    msg |= ((u32)(q[0] & 0x7F) << 8) | ((u32)(data & 0x7F) << 4);
                    q += 2;
                }
                break;
            default:
                break;
        }
        sasnd_event_post(msg | t->part);
        if (more) {
            p = q;
            goto events;
        }
        delta = *q++;
        if (delta & 0x80) {
            delta = (((delta & 0x7F) << 7) | (*q++ & 0x7F)) & 0x3FFF;
        }
        t->time = (s32)((u32)t->time + (delta << 16));
        t->pos = q;
    }
}

/* Driver command 0x00 for the sequencer: stops tracks (bit 7 of the message: only the tracks of part
 * msg & 0xF, with exceptions by kind). Data 2 above 0x19 is ignored. */
/* @orig main 0x800692A4 */
void sasnd_seq_stop(u32 msg) {
    u8 i;
    u32 part;
    u32 own;
    SasndTrack* t;

    if ((msg & 0xFF00) > 0x1900) {
        return;
    }
    part = msg & 0xF;
    own = msg & 0x80;
    switch (msg & 0xFFFFFF00u) {
        case 0xA0000100:
            /* all tracks; own: those of the other parts and the direct ones of the part */
            for (i = 0; i < SASND_TRACKS; i++) {
                t = &g_sasnd_work->tracks[i];
                if (own == 0) {
                    t->flags = 0;
                } else if (part != t->part) {
                    t->flags = 0;
                } else if (t->type & SASND_SEQ_DIRECT) {
                    t->flags = 0;
                }
            }
            break;
        case 0xA0000200:
            /* list tracks; own: those of the other parts */
            for (i = 0; i < SASND_TRACKS; i++) {
                t = &g_sasnd_work->tracks[i];
                if (t->type & SASND_SEQ_DIRECT) {
                    continue;
                }
                if (own == 0) {
                    t->flags = 0;
                } else if (part != t->part) {
                    t->flags = 0;
                }
            }
            break;
        case 0xA0000300:
            /* direct tracks */
            for (i = 0; i < SASND_TRACKS; i++) {
                t = &g_sasnd_work->tracks[i];
                if (t->type & SASND_SEQ_DIRECT) {
                    t->flags = 0;
                }
            }
            break;
        case 0xA0001100:
            /* the tracks of the part; own: its direct ones */
            for (i = 0; i < SASND_TRACKS; i++) {
                t = &g_sasnd_work->tracks[i];
                if (part != t->part) {
                    continue;
                }
                if (own == 0) {
                    t->flags = 0;
                } else if (t->type & SASND_SEQ_DIRECT) {
                    t->flags = 0;
                }
            }
            break;
        case 0xA0001200:
            /* the list tracks of the part */
            if (own != 0) {
                return;
            }
            for (i = 0; i < SASND_TRACKS; i++) {
                t = &g_sasnd_work->tracks[i];
                if (part == t->part && !(t->type & SASND_SEQ_DIRECT)) {
                    t->flags = 0;
                }
            }
            break;
        case 0xA0001300:
            /* the direct tracks of the part */
            for (i = 0; i < SASND_TRACKS; i++) {
                t = &g_sasnd_work->tracks[i];
                if (part == t->part && (t->type & SASND_SEQ_DIRECT)) {
                    t->flags = 0;
                }
            }
            break;
        default:
            break;
    }
}

/* Sequencer messages: 0xA0 driver commands 0x00 (stop), 0x02 / 0x03 (pause / resume the list tracks
 * of a part), 0x09 (the next sequence of a part fades in), 0x0A (fade the direct tracks of a part
 * out); any other status starts the sequence (msg >> 16, index data 2) found in the loaded banks on a
 * track (the error callback gets -3 when no bank has it). */
/* @orig main 0x8006953C */
void sasnd_seq_command(u32 msg) {
    SasndWork* work;
    s8 bank = -1;
    u8 b;
    u8 j;
    u8 last;
    u8 k;
    u8 slot;
    u8 type;
    BOOL found;
    u32 id;
    u32 index;
    u32 offset;
    u32 part;
    u8* tbld;
    const u8* table = NULL;
    const u8* entry = NULL;
    const u8* sub;
    const u8* seq;
    SasndTrack* t;

    if ((msg >> 24) == 0xA0) {
        part = msg & 0xF;
        switch (msg & 0x00FF0000) {
            case (u32)SASND_CMD_SYSTEM << 16:
                sasnd_seq_stop(msg);
                break;
            case (u32)SASND_CMD_PAUSE << 16:
                for (k = 0; k < SASND_TRACKS; k++) {
                    t = &g_sasnd_work->tracks[k];
                    if (part == t->part && t->flags != 0 && !(t->type & SASND_SEQ_DIRECT)) {
                        t->flags |= SASND_TRACK_PAUSED;
                    }
                }
                break;
            case (u32)SASND_CMD_RESUME << 16:
                for (k = 0; k < SASND_TRACKS; k++) {
                    t = &g_sasnd_work->tracks[k];
                    if (part == t->part && t->flags != 0 && !(t->type & SASND_SEQ_DIRECT)) {
                        t->flags &= ~SASND_TRACK_PAUSED;
                    }
                }
                break;
            case (u32)SASND_CMD_SEQ_FADE_IN << 16:
                g_sasnd_work->seq_fade_part = (u8)part;
                g_sasnd_work->seq_fade_step = s_seq_fade_steps[(msg >> 8) & 0x7F];
                break;
            case (u32)SASND_CMD_SEQ_FADE_OUT << 16:
                for (k = 0; k < SASND_TRACKS; k++) {
                    t = &g_sasnd_work->tracks[k];
                    if (t->flags != 0 && (t->type & SASND_SEQ_DIRECT) && part == t->part) {
                        t->flags |= SASND_TRACK_FADING | SASND_TRACK_FADE_OUT;
                        t->level_step = s_seq_fade_steps[(msg >> 8) & 0x7F];
                        t->level_step = -t->level_step;
                    }
                }
                break;
            default:
                break;
        }
        return;
    }

    /* find the sequence id in the sequence tables of the loaded banks */
    work = g_sasnd_work;
    id = msg >> 16;
    found = FALSE;
    for (b = 0; b < SASND_BANKS; b++) {
        tbld = work->banks[b].tbld;
        if (tbld == NULL) {
            continue;
        }
        table = sasnd_tbld_table(tbld, SASND_TBLD_SEQUENCES);
        last = table[0];
        for (j = 0; j <= last; j++) {
            entry = table + 4 + j * 4;
            if ((read_be_u32(entry) >> 16) == id) {
                found = TRUE;
                break;
            }
        }
        if (found) {
            bank = (s8)b;
            break;
        }
    }
    if (bank == -1) {
        if (work->error_callback != NULL) {
            work->error_callback(-3, msg);
        }
        return;
    }

    index = (msg >> 8) & 0xFF;
    sub = table + (read_be_u32(entry) & 0xFFFF);
    if (index > sub[0]) {
        return;
    }
    offset = read_be_u32(sub + 4 + index * 4);
    if (offset == 0) {
        return;
    }
    seq = table + offset;

    /* the track: the list track of the bank, the direct track of the same group, a free one, a direct one */
    slot = 0x7F;
    type = seq[0];
    if (!(type & SASND_SEQ_DIRECT)) {
        for (k = 0; k < SASND_TRACKS; k++) {
            t = &work->tracks[k];
            if (t->flags != 0 && t->part == bank && !(t->type & SASND_SEQ_DIRECT)) {
                slot = k;
                break;
            }
        }
    } else if ((type & SASND_SEQ_EXCLUSIVE) == SASND_SEQ_EXCLUSIVE) {
        for (k = 0; k < SASND_TRACKS; k++) {
            t = &work->tracks[k];
            if (t->flags != 0 && (t->type & 0xF) == (type & 0xF)) {
                slot = k;
                break;
            }
        }
    }
    if (slot == 0x7F) {
        for (k = 0; k < SASND_TRACKS; k++) {
            if (work->tracks[k].flags == 0) {
                slot = k;
                break;
            }
        }
    }
    if (slot == 0x7F) {
        for (k = 0; k < SASND_TRACKS; k++) {
            if (work->tracks[k].type & SASND_SEQ_DIRECT) {
                slot = k;
                break;
            }
        }
    }
    /* port: when no track is found (all 16 play list sequences of other banks) the console sets up
     * "track" 0x7F, beyond the table (it overwrites the end of voice 15's volume LFO articulator) and
     * never plays it; natively nothing is written. */
    if (slot < SASND_TRACKS) {
        t = &work->tracks[slot];
        t->part = (u8)bank;
        t->tempo = 0x10000;
        t->msg = msg;
        t->time = 0;
        t->type = seq[0];
        if (!(t->type & SASND_SEQ_DIRECT)) {
            t->flags = SASND_TRACK_ON | SASND_TRACK_START_ON;
            t->base = seq;
            t->list = seq + 4;
            t->pos = s_seq_end;
            if (g_sasnd_work->seq_fade_step == 0) {
                t->level = SASND_LEVEL_MAX;
                t->level_prev = SASND_LEVEL_MAX;
            } else if ((s32)g_sasnd_work->seq_fade_part == bank) {
                t->level_step = (s32)g_sasnd_work->seq_fade_step;
                t->level = 0;
                t->level_prev = 0;
                /* gives SASND_TRACK_START_OFF alone (the console code; the first 0x80 list entry then
                 * clears it, which frees the track) */
                t->flags ^= SASND_TRACK_ON | SASND_TRACK_START_ON | SASND_TRACK_START_OFF;
                g_sasnd_work->seq_fade_step = 0;
            } else {
                t->level = SASND_LEVEL_MAX;
                t->level_prev = SASND_LEVEL_MAX;
            }
        } else {
            t->flags = SASND_TRACK_ON;
            t->list = NULL; /* port: the console stores 0xFF000000 (no list) */
            t->pos = seq + 1;
        }
    }
    sasnd_seq_update();
}

/* Driver commands for the sequencer from sasnd_execute_message (unless they came through the queue,
 * which already ran them: bit 6). */
/* @orig main 0x80069AE0 */
void sasnd_seq_message(void) {
    u32 msg = g_sasnd_work->msg;

    if (!(msg & SASND_MSG_NO_FORWARD)) {
        sasnd_seq_command(msg);
    }
}

/* Stops SASND_VOICE_EXT voices at once: command 0xA0000500 all of them, 0xA0001500 those of `part`. */
/* @orig main 0x80069B10 */
static void sasnd_ext_voices_stop(s32 command, u32 part) {
    u32 code = (u32)command + 0x60000000u;
    u8 i;
    SasndVoice* v;

    part &= 0xF;
    for (i = 0; i < SASND_VOICES; i++) {
        v = &g_sasnd_work->voices[i];
        if (code == 0x500) {
            if (v->state != SASND_VOICE_EXT) {
                continue;
            }
        } else if (code == 0x1500) {
            if (v->state != SASND_VOICE_EXT || v->ext_part != part) {
                continue;
            }
        } else {
            continue;
        }
        AXSetVoiceState(v->vpb, AX_PB_STATE_STOP);
        MIXReleaseChannel(v->vpb);
        AXFreeVoice(v->vpb);
        v->vpb = NULL;
        AXARTRemoveSound(&v->sound);
        if (v->state != SASND_VOICE_FREE) {
            v->state = SASND_VOICE_FREE;
            v->msg = 0;
            v->key_state = SASND_KEY_NONE;
            v->unk_28 = 0;
        }
    }
}

static s32 sasnd_ext_voice_level(SasndTone* tone, u8 part);

/* Recomputes the level of the SASND_VOICE_EXT voices (of `part` unless `all`). */
static void sasnd_ext_update_levels(u32 all, u32 part) {
    u32 i;
    SasndVoice* v;
    s32 level;

    for (i = 0; i < SASND_VOICES; i++) {
        v = &g_sasnd_work->voices[i];
        if (v->state != SASND_VOICE_EXT) {
            continue;
        }
        if (all != SASND_MSG_ALL_PARTS && part != v->ext_part) {
            continue;
        }
        level = sasnd_ext_voice_level(v->tone, v->ext_part);
        v->volume.attenuation = SASND_FIX16(level - (v->volume_mod.attenuation >> 16));
        v->level = level;
    }
}

/* Controls the SASND_VOICE_EXT voices of `part` (bit 4: all parts): 0xA0120000 sets the part level
 * (0..127), 0xA0220000 the part volume (0.1 dB), 0xA0000500 / 0xA0001500 stop voices. Returns 0, -1 for
 * an unknown command. */
/* @orig main 0x80069CE4 */
s32 sasnd_ext_control(u32 part, s32 command, s32 value) {
    BOOL level = OSDisableInterrupts();
    u32 all;
    u32 index;
    u8 i;

    switch ((u32)command) {
        case 0xA0120000:
            all = part & SASND_MSG_ALL_PARTS;
            index = part & 0xFFFF;
            if (all == SASND_MSG_ALL_PARTS) {
                for (i = 0; i < SASND_PARTS; i++) {
                    g_sasnd_work->parts[i].ext_level = (u8)(value & 0x7F);
                }
            } else {
                g_sasnd_work->parts[index & 0xF].ext_level = (u8)(value & 0x7F);
            }
            sasnd_ext_update_levels(all, index & 0xF);
            break;
        case 0xA0000500:
        case 0xA0001500:
            sasnd_ext_voices_stop(command, part);
            break;
        case 0xA0220000:
            all = part & SASND_MSG_ALL_PARTS;
            index = part & 0xFFFF;
            if (all == SASND_MSG_ALL_PARTS) {
                for (i = 0; i < SASND_PARTS; i++) {
                    g_sasnd_work->ext_part_volume[i] = (s16)value;
                }
            } else {
                g_sasnd_work->ext_part_volume[index & 0xF] = (s16)value;
            }
            sasnd_ext_update_levels(all, index & 0xF);
            break;
        default:
            OSRestoreInterrupts(level);
            return -1;
    }
    OSRestoreInterrupts(level);
    return 0;
}

/* Level (0.1 dB, at least -960) of a SASND_VOICE_EXT voice: the tone's volume through its velocity
 * curve (of the bank of cur_part), the global and part levels, the part volume and the master level and
 * volume. */
/* @orig main 0x80069FCC */
static s32 sasnd_ext_voice_level(SasndTone* tone, u8 part) {
    u8* tbld = g_sasnd_work->banks[g_sasnd_work->cur_part].tbld;
    const u8* curve = sasnd_tbld_table(tbld, SASND_TBLD_CURVES) + 4 + tone->ext_vel_curve[0] * 128;
    u8 value = curve[tone->volume];
    f32 db;
    f32 total;
    s32 level;

    if (value != 0) {
        db = (f32)(20.0 * msl_log10((f32)value / 255.0f));
    } else {
        db = -960.0f;
    }
    if (g_sasnd_work->ext_level != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)g_sasnd_work->ext_level / 127.0f));
    } else {
        db = -960.0f;
    }
    if (g_sasnd_work->parts[part].ext_level != 0) {
        db = db + (f32)(20.0 * msl_log10((f32)g_sasnd_work->parts[part].ext_level / 127.0f));
    } else {
        db = -960.0f;
    }
    level = g_sasnd_work->ext_part_volume[part];
    if (g_sasnd_work->master_level != 0) {
        total = db + (f32)(20.0 * msl_log10((f32)g_sasnd_work->master_level / 127.0f));
    } else {
        total = -960.0f;
    }
    level += g_sasnd_work->master_volume;
    level += (s16)sasnd_fctiwz((f64)(10.0f * total));
    if (level < -960) {
        level = -960;
    }
    return level;
}

/* Default levels of the SASND_VOICE_EXT voices. */
/* @orig main 0x8006A1F8 */
static void sasnd_ext_reset(void) {
    u32 i;

    g_sasnd_work->ext_level = 0x7F;
    g_sasnd_work->unk_5A0C = 1;
    for (i = 0; i < SASND_PARTS; i++) {
        g_sasnd_work->parts[i].ext_level = 0x7F;
        g_sasnd_work->parts[i].unk_0F = 0x40;
    }
    for (i = 0; i < SASND_VOICES; i++) {
        g_sasnd_work->voices[i].unk_28 = 0;
        g_sasnd_work->voices[i].ext_part = 0xFF;
    }
}
