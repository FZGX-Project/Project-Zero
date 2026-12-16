// AXART natively: articulator evaluation (pitch, volume, aux volumes, envelopes, LFO modulation,
// panning, ITD, 3D) pushed to AX and MIX every AX frame, following the console library of this
// game's SDK generation (measured from the game's copy, including its unit conventions: the main
// volume sum is 16.16 and shifted down, the aux sums are passed to MIX unshifted).
#include <cmath>

#include "dolphin/ax.h"
#include "dolphin/axart.h"
#include "dolphin/mix.h"
#include "dolphin/os.h"

extern "C" {

// LFO waveforms (64 samples, one period each); filled at start-up, see WaveformInit.
f32 AXARTSine[AXART_SINE_SAMPLES];
f32 AXARTSquare[AXART_SQUARE_SAMPLES];
f32 AXARTSaw[AXART_SAW_SAMPLES];
f32 AXARTReverseSaw[AXART_REVSAW_SAMPLES];
f32 AXARTTriangle[AXART_TRIANGLE_SAMPLES];
// The noise waveform is a fixed table of the console library.
f32 AXARTNoise[AXART_NOISE_SAMPLES] = {
    -0.759363f, -0.805919f, -0.620150f, -0.783020f, 0.263439f, 0.467792f, -0.102506f, 0.700646f,
    0.852924f, 0.586413f, 0.327630f, 0.313143f, 0.660090f, 0.778686f, -0.698379f, -0.635841f,
    -0.087795f, 0.577847f, 0.887183f, -0.325427f, -0.890347f, 0.111084f, -0.325035f, 0.439950f,
    -0.625060f, -0.515152f, -0.299054f, -0.353217f, 0.512053f, 0.039310f, 0.869222f, -0.626512f,
    0.017653f, 0.891789f, -0.191419f, 0.411077f, 0.965653f, 0.134522f, -0.761372f, 0.543137f,
    -0.887949f, 0.454729f, 0.860104f, -0.005229f, 0.286820f, -0.036344f, -0.976264f, -0.400756f,
    0.662483f, -0.440990f, -0.024790f, 0.066671f, -0.045242f, 0.150543f, 0.810762f, -0.356050f,
    0.364502f, 0.637640f, -0.212945f, 0.394563f, 0.496392f, 0.727584f, -0.564585f, 0.040292f,
};
}  // extern "C"

namespace {

AXART_SOUND* g_sounds = nullptr;
f32 g_doppler_scale = 20.0f;
f32 g_distance_scale = 40.0f;

// AXARTCents tables: the console library's constants are the exact powers rounded half-up to six
// decimals, which is what is computed here.
f32 g_cents_fine[100];     // 2^(c / 1200), c = 0..99
f32 g_cents_octave[12];    // 2^o
f32 g_cents_semitone[12];  // 2^(s / 12)
f32 g_cents_down[128];     // 2^(-n / 12), n semitones down

f32 round_decimals(double x, double scale) { return static_cast<f32>(std::floor(x * scale + 0.5) / scale); }

// The console waveforms (sine rounded half-up to five decimals, exact ramps) and the cents tables.
struct TableInit {
  TableInit() {
    for (int i = 0; i < 64; i++) {
      AXARTSine[i] = round_decimals(std::sin(6.283185307179586 * i / 64.0), 1e5);
      AXARTSquare[i] = i < 32 ? 1.0f : -1.0f;
      AXARTSaw[i] = -1.0f + i / 32.0f;
      AXARTReverseSaw[i] = 1.0f - i / 32.0f;
      AXARTTriangle[i] = i <= 16 ? i / 16.0f : i <= 48 ? 2.0f - i / 16.0f : i / 16.0f - 4.0f;
    }
    for (int i = 0; i < 100; i++) g_cents_fine[i] = round_decimals(std::pow(2.0, i / 1200.0), 1e6);
    for (int i = 0; i < 12; i++) g_cents_octave[i] = static_cast<f32>(1 << i);
    for (int i = 0; i < 12; i++) g_cents_semitone[i] = round_decimals(std::pow(2.0, i / 12.0), 1e6);
    for (int i = 0; i < 128; i++) g_cents_down[i] = round_decimals(std::pow(2.0, -i / 12.0), 1e6);
  }
} g_table_init;

void pitch_env(AXART_PITCH_ENV* a) {
  if (a->cents == a->target) return;
  a->cents += a->delta;
  if (a->delta > 0) {
    if (a->cents > a->target) a->cents = a->target;
  } else if (a->delta < 0) {
    if (a->cents < a->target) a->cents = a->target;
  }
}

void volume_env(AXART_VOLUME_ENV* a) {
  if (a->attenuation == a->target) return;
  a->attenuation += a->delta;
  if (a->delta > 0) {
    if (a->attenuation > a->target) a->attenuation = a->target;
  } else if (a->delta < 0) {
    if (a->attenuation < a->target) a->attenuation = a->target;
  }
}

s32 modulate(s32 depth, const AXART_LFO& lfo) { return static_cast<s32>(static_cast<f32>(depth) * lfo.output); }

u32 angle_index(f32 radians) {  // 0..359 degrees
  const f32 deg = 360.0f * (radians / 6.2831855f);
  if (radians > 0.0f) return static_cast<u32>(deg) % 360u;
  if (radians < 0.0f) return static_cast<u32>(360.0f + deg) % 360u;
  return 0;
}

// Evaluates a sound's articulators and pushes the result to AX/MIX. `step` advances envelopes and
// LFOs (AXARTServiceSound); AXARTAddSound evaluates the current values only.
void evaluate(AXART_SOUND* sound, bool step) {
  s32 auxB = 0, auxA = 0, volume = 0, pitch = 0;
  u32 pan = 64, span = 127, src = AX_SRC_TYPE_LINEAR;
  u16 itdR = 0, itdL = 0;
  f32 ratio = sound->sampleRate / 32000.0f;
  for (AXART_ART* art = sound->articulators; art; art = static_cast<AXART_ART*>(art->next)) {
    switch (art->type) {
      case AXART_TYPE_3D: {
        auto* a = reinterpret_cast<AXART_3D*>(art);
        AXART3D(a);
        ratio += a->pitch;
        pan = a->pan;
        span = a->span;
        volume += a->attenuation;
        itdL = a->itdL;
        itdR = a->itdR;
        src = a->src;
        break;
      }
      case AXART_TYPE_PANNING: {
        auto* a = reinterpret_cast<AXART_PANNING*>(art);
        pan = a->pan;
        span = a->span;
        break;
      }
      case AXART_TYPE_ITD: {
        auto* a = reinterpret_cast<AXART_ITD*>(art);
        itdL = a->itdL;
        itdR = a->itdR;
        break;
      }
      case AXART_TYPE_SRCTYPE: src = reinterpret_cast<AXART_SRC*>(art)->src; break;
      case AXART_TYPE_PITCH: pitch += reinterpret_cast<AXART_PITCH*>(art)->cents; break;
      case AXART_TYPE_PITCH_ENV: {
        auto* a = reinterpret_cast<AXART_PITCH_ENV*>(art);
        if (step) pitch_env(a);
        pitch += a->cents;
        break;
      }
      case AXART_TYPE_PITCH_MOD: {
        auto* a = reinterpret_cast<AXART_PITCH_MOD*>(art);
        if (step) AXARTLfo(&a->lfo);
        pitch += modulate(a->cents, a->lfo);
        break;
      }
      case AXART_TYPE_VOLUME: volume += reinterpret_cast<AXART_VOLUME*>(art)->attenuation; break;
      case AXART_TYPE_AUXA_VOLUME: auxA += reinterpret_cast<AXART_VOLUME*>(art)->attenuation; break;
      case AXART_TYPE_AUXB_VOLUME: auxB += reinterpret_cast<AXART_VOLUME*>(art)->attenuation; break;
      case AXART_TYPE_VOLUME_ENV:
      case AXART_TYPE_AUXA_VOLUME_ENV:
      case AXART_TYPE_AUXB_VOLUME_ENV: {
        auto* a = reinterpret_cast<AXART_VOLUME_ENV*>(art);
        if (step) volume_env(a);
        s32& sum = art->type == AXART_TYPE_VOLUME_ENV ? volume : art->type == AXART_TYPE_AUXA_VOLUME_ENV ? auxA : auxB;
        sum += a->attenuation;
        break;
      }
      case AXART_TYPE_VOLUME_MOD:
      case AXART_TYPE_AUXA_VOLUME_MOD:
      case AXART_TYPE_AUXB_VOLUME_MOD: {
        auto* a = reinterpret_cast<AXART_VOLUME_MOD*>(art);
        if (step) AXARTLfo(&a->lfo);
        s32& sum = art->type == AXART_TYPE_VOLUME_MOD ? volume : art->type == AXART_TYPE_AUXA_VOLUME_MOD ? auxA : auxB;
        sum += modulate(a->attenuation, a->lfo);
        break;
      }
      default: break;
    }
  }
  ratio *= AXARTCents(pitch >> 16);
  AXVPB* vpb = sound->axvpb;
  AXSetVoiceSrcType(vpb, src & 0xFF);
  AXSetVoiceSrcRatio(vpb, ratio);
  AXSetVoiceItdTarget(vpb, itdL, itdR);
  if (step) {
    MIXSetInput(vpb, volume >> 16);
    MIXSetAuxA(vpb, auxA);  // console behaviour: the aux sums are not shifted
    MIXSetAuxB(vpb, auxB);
    MIXSetPan(vpb, static_cast<int>(pan & 0xFF));
    MIXSetSPan(vpb, static_cast<int>(span & 0xFF));
  } else {
    MIXInitChannel(vpb, 0, volume >> 16, auxA, auxB, static_cast<int>(pan & 0xFF), static_cast<int>(span & 0xFF), 0);
  }
}

void init_art(AXART_ART* art, u32 type) {
  art->next = nullptr;
  art->type = type;
}

void init_volume(AXART_VOLUME* a, u32 type) {
  init_art(&a->art, type);
  a->attenuation = 0;
}

void init_volume_env(AXART_VOLUME_ENV* a, u32 type) {
  init_art(&a->art, type);
  a->delta = a->target = a->attenuation = 0;
}

void init_volume_mod(AXART_VOLUME_MOD* a, u32 type) {
  init_art(&a->art, type);
  AXARTInitLfo(&a->lfo, AXARTSine, AXART_SINE_SAMPLES, 0.0f);
  a->attenuation = 0;
}

}  // namespace

extern "C" {

void AXARTInit(void) {
  g_sounds = nullptr;
  AXARTSet3DDistanceScale(40.0f);
  AXARTSet3DDopplerScale(20.0f);
}

void AXARTQuit(void) {
  const BOOL level = OSDisableInterrupts();
  for (AXART_SOUND* s = g_sounds; s; s = static_cast<AXART_SOUND*>(s->next)) MIXReleaseChannel(s->axvpb);
  g_sounds = nullptr;
  OSRestoreInterrupts(level);
}

void AXARTServiceSounds(void) {
  for (AXART_SOUND* s = g_sounds; s; s = static_cast<AXART_SOUND*>(s->next)) AXARTServiceSound(s);
}

void AXARTServiceSound(AXART_SOUND* sound) { evaluate(sound, true); }

void AXARTInitSound(AXART_SOUND* sound, AXVPB* voice, u32 sampleRate) {
  sound->axvpb = voice;
  sound->sampleRate = static_cast<f32>(sampleRate);
  sound->articulators = nullptr;
}

void AXARTAddSound(AXART_SOUND* sound) {
  AXSetVoiceItdOn(sound->axvpb);
  evaluate(sound, false);
  const BOOL level = OSDisableInterrupts();
  if (g_sounds) {
    g_sounds->prev = sound;
    sound->next = g_sounds;
  } else {
    sound->next = nullptr;
  }
  sound->prev = nullptr;
  g_sounds = sound;
  OSRestoreInterrupts(level);
}

void AXARTRemoveSound(AXART_SOUND* sound) {
  const BOOL level = OSDisableInterrupts();
  auto* next = static_cast<AXART_SOUND*>(sound->next);
  auto* prev = static_cast<AXART_SOUND*>(sound->prev);
  if (sound == g_sounds) {
    g_sounds = next;
    if (g_sounds) g_sounds->prev = nullptr;
  } else if (prev) {
    prev->next = next;
    if (next) next->prev = prev;
  }
  OSRestoreInterrupts(level);
  MIXReleaseChannel(sound->axvpb);
}

void AXARTAddArticulator(AXART_SOUND* sound, AXART_ART* articulator) {
  articulator->next = sound->articulators;
  sound->articulators = articulator;
}

void AXARTInitLfo(AXART_LFO* lfo, f32* samples, u32 length, f32 delta) {
  lfo->lfo = samples;
  lfo->length = length;
  lfo->delta = delta;
  lfo->sampleIndex = 0;
  lfo->counter = 0.0f;
  lfo->sample1 = 0.0f;
  lfo->sample = 0.0f;
  lfo->output = 0.0f;
}

void AXARTLfo(AXART_LFO* lfo) {
  lfo->counter += lfo->delta;
  if (lfo->counter >= 1.0f) {
    const u32 advance = static_cast<u32>(lfo->counter);
    lfo->counter = 0.0f;  // console behaviour: the fraction is dropped
    lfo->sampleIndex = (lfo->sampleIndex + advance) % lfo->length;
    lfo->sample1 = lfo->sample;
    lfo->sample = lfo->lfo[lfo->sampleIndex];
  }
  lfo->output = lfo->sample1 - lfo->counter * (lfo->sample1 - lfo->sample);
}

void AXARTPitchEnv(AXART_PITCH_ENV* articulator) { pitch_env(articulator); }
void AXARTVolumeEnv(AXART_VOLUME_ENV* articulator) { volume_env(articulator); }

// port: the console mapped the angles through 360-entry tables; this game creates no 3D
// articulators (AXARTInitArt3D was not linked), so an equal-power approximation is used.
void AXART3D(AXART_3D* a) {
  if (!a->update) return;
  const u32 h = angle_index(a->hAngle);
  a->update = 0;
  const f32 rad = static_cast<f32>(h) * (6.2831855f / 360.0f);
  const f32 side = std::sin(rad), front = std::cos(rad);
  a->pan = static_cast<u8>(std::lrintf(63.5f + 63.5f * side));
  a->span = static_cast<u8>(std::lrintf(63.5f + 63.5f * front));
  a->itdL = static_cast<u16>(side > 0.0f ? std::lrintf(side * 15.0f) : 0);
  a->itdR = static_cast<u16>(side < 0.0f ? std::lrintf(-side * 15.0f) : 0);
  a->src = AX_SRC_TYPE_4TAP_16K;
  a->pitch = a->closingSpeed / g_doppler_scale;
  a->attenuation = static_cast<s32>(-3932160.0f * (a->dist / g_distance_scale));
}

void AXARTInitArt3D(AXART_3D* a) {
  init_art(&a->art, AXART_TYPE_3D);
  a->hAngle = a->vAngle = a->dist = a->closingSpeed = 0.0f;
  a->update = 1;
  a->pan = 64;
  a->span = 127;
  a->src = AX_SRC_TYPE_4TAP_16K;
  a->itdL = a->itdR = 0;
  a->pitch = 0.0f;
  a->attenuation = 0;
}
void AXARTInitArtPanning(AXART_PANNING* a) {
  init_art(&a->art, AXART_TYPE_PANNING);
  a->pan = 64;
  a->span = 127;
}
void AXARTInitArtItd(AXART_ITD* a) {
  init_art(&a->art, AXART_TYPE_ITD);
  a->itdL = a->itdR = 0;
}
void AXARTInitArtSrctype(AXART_SRC* a) {
  init_art(&a->art, AXART_TYPE_SRCTYPE);
  a->src = AX_SRC_TYPE_LINEAR;
}
void AXARTInitArtPitch(AXART_PITCH* a) {
  init_art(&a->art, AXART_TYPE_PITCH);
  a->cents = 0;
}
void AXARTInitArtPitchEnv(AXART_PITCH_ENV* a) {
  init_art(&a->art, AXART_TYPE_PITCH_ENV);
  a->delta = a->target = a->cents = 0;
}
void AXARTInitArtPitchMod(AXART_PITCH_MOD* a) {
  init_art(&a->art, AXART_TYPE_PITCH_MOD);
  AXARTInitLfo(&a->lfo, AXARTSine, AXART_SINE_SAMPLES, 0.0f);
  a->cents = 0;
}
void AXARTInitArtVolume(AXART_VOLUME* a) { init_volume(a, AXART_TYPE_VOLUME); }
void AXARTInitArtAuxAVolume(AXART_AUXA_VOLUME* a) { init_volume(a, AXART_TYPE_AUXA_VOLUME); }
void AXARTInitArtAuxBVolume(AXART_AUXB_VOLUME* a) { init_volume(a, AXART_TYPE_AUXB_VOLUME); }
void AXARTInitArtVolumeEnv(AXART_VOLUME_ENV* a) { init_volume_env(a, AXART_TYPE_VOLUME_ENV); }
void AXARTInitArtAuxAVolumeEnv(AXART_AUXA_VOLUME_ENV* a) { init_volume_env(a, AXART_TYPE_AUXA_VOLUME_ENV); }
void AXARTInitArtAuxBVolumeEnv(AXART_AUXB_VOLUME_ENV* a) { init_volume_env(a, AXART_TYPE_AUXB_VOLUME_ENV); }
void AXARTInitArtVolumeMod(AXART_VOLUME_MOD* a) { init_volume_mod(a, AXART_TYPE_VOLUME_MOD); }
void AXARTInitArtAuxAVolumeMod(AXART_AUXA_VOLUME_MOD* a) { init_volume_mod(a, AXART_TYPE_AUXA_VOLUME_MOD); }
void AXARTInitArtAuxBVolumeMod(AXART_AUXB_VOLUME_MOD* a) { init_volume_mod(a, AXART_TYPE_AUXB_VOLUME_MOD); }

f32 AXARTCents(s32 cents) {
  if (cents > 0) {
    const s32 octave = cents / 1200, semitone = (cents % 1200) / 100;
    const f32 oct = octave < 12 ? g_cents_octave[octave] : 2048.0f;  // port: bounded
    return g_cents_fine[cents % 100] * (oct * g_cents_semitone[semitone]);
  }
  if (cents < 0) {
    s32 semis = cents / 100, fine = cents - semis * 100;
    if (fine != 0) {
      fine += 100;
      semis -= 1;
    }
    const s32 down = -semis;
    return (down < 128 ? g_cents_down[down] : 0.0f) * g_cents_fine[fine];  // port: bounded
  }
  return 1.0f;
}

void AXARTSet3DDistanceScale(f32 scale) { g_distance_scale = scale; }
void AXARTSet3DDopplerScale(f32 scale) { g_doppler_scale = scale; }

}  // extern "C"
