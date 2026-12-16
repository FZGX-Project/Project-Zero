/* AXART: articulators (pitch / volume envelopes and LFOs, panning, 3D) evaluated every AX frame by
 * AXARTServiceSounds and pushed to AX and MIX. The structures are embedded in the sound driver's
 * own voice structures, so their field names and order follow the console library (console offsets
 * in comments). Fixed-point conventions: cents and attenuations are 16.16 (cents << 16,
 * (dB * 10) << 16). */
#ifndef DOLPHIN_AXART_H
#define DOLPHIN_AXART_H

#include "dolphin/ax.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define AXART_TYPE_3D 1
#define AXART_TYPE_PANNING 2
#define AXART_TYPE_ITD 3
#define AXART_TYPE_SRCTYPE 4
#define AXART_TYPE_PITCH 5
#define AXART_TYPE_PITCH_ENV 6
#define AXART_TYPE_PITCH_MOD 7
#define AXART_TYPE_VOLUME 8
#define AXART_TYPE_AUXA_VOLUME 9
#define AXART_TYPE_AUXB_VOLUME 10
#define AXART_TYPE_VOLUME_ENV 11
#define AXART_TYPE_AUXA_VOLUME_ENV 12
#define AXART_TYPE_AUXB_VOLUME_ENV 13
#define AXART_TYPE_VOLUME_MOD 14
#define AXART_TYPE_AUXA_VOLUME_MOD 15
#define AXART_TYPE_AUXB_VOLUME_MOD 16

typedef struct AXART_ART {
    void* next; /* 0x0 */
    u32 type;   /* 0x4 AXART_TYPE_* */
} AXART_ART;

typedef struct AXART_LFO {
    f32* lfo;        /* 0x00 one period of the waveform */
    u32 length;      /* 0x04 samples in `lfo` */
    f32 delta;       /* 0x08 waveform samples advanced per AX frame */
    u32 sampleIndex; /* 0x0C */
    f32 counter;     /* 0x10 */
    f32 sample1;     /* 0x14 */
    f32 sample;      /* 0x18 */
    f32 output;      /* 0x1C */
} AXART_LFO;

typedef struct AXART_3D {
    AXART_ART art;    /* 0x00 */
    f32 hAngle;       /* 0x08 radians, 0 = front, positive = right */
    f32 vAngle;       /* 0x0C radians */
    f32 dist;         /* 0x10 */
    f32 closingSpeed; /* 0x14 positive = approaching */
    u32 update;       /* 0x18 set to recompute the outputs below */
    u8 pan;           /* 0x1C outputs */
    u8 span;          /* 0x1D */
    u8 src;           /* 0x1E */
    u16 itdL;         /* 0x20 */
    u16 itdR;         /* 0x22 */
    f32 pitch;        /* 0x24 added to the pitch ratio (Doppler) */
    s32 attenuation;  /* 0x28 */
} AXART_3D;

typedef struct AXART_PANNING {
    AXART_ART art;
    u8 pan;  /* 0x8 */
    u8 span; /* 0x9 */
} AXART_PANNING;

typedef struct AXART_ITD {
    AXART_ART art;
    u16 itdL; /* 0x8 */
    u16 itdR; /* 0xA */
} AXART_ITD;

typedef struct AXART_SRC {
    AXART_ART art;
    u8 src; /* 0x8 AX_SRC_TYPE_* */
} AXART_SRC;

typedef struct AXART_PITCH {
    AXART_ART art;
    s32 cents; /* 0x8 */
} AXART_PITCH;

typedef struct AXART_PITCH_ENV {
    AXART_ART art;
    s32 delta;  /* 0x8 per AX frame */
    s32 target; /* 0xC */
    s32 cents;  /* 0x10 */
} AXART_PITCH_ENV;

typedef struct AXART_PITCH_MOD {
    AXART_ART art;
    AXART_LFO lfo; /* 0x8 */
    s32 cents;     /* 0x28 depth */
} AXART_PITCH_MOD;

typedef struct AXART_VOLUME {
    AXART_ART art;
    s32 attenuation; /* 0x8 */
} AXART_VOLUME;

typedef AXART_VOLUME AXART_AUXA_VOLUME;
typedef AXART_VOLUME AXART_AUXB_VOLUME;

typedef struct AXART_VOLUME_ENV {
    AXART_ART art;
    s32 delta;       /* 0x8 per AX frame */
    s32 target;      /* 0xC */
    s32 attenuation; /* 0x10 */
} AXART_VOLUME_ENV;

typedef AXART_VOLUME_ENV AXART_AUXA_VOLUME_ENV;
typedef AXART_VOLUME_ENV AXART_AUXB_VOLUME_ENV;

typedef struct AXART_VOLUME_MOD {
    AXART_ART art;
    AXART_LFO lfo;   /* 0x8 */
    s32 attenuation; /* 0x28 depth */
} AXART_VOLUME_MOD;

typedef AXART_VOLUME_MOD AXART_AUXA_VOLUME_MOD;
typedef AXART_VOLUME_MOD AXART_AUXB_VOLUME_MOD;

typedef struct AXART_SOUND {
    void* next;              /* 0x00 */
    void* prev;              /* 0x04 */
    AXVPB* axvpb;            /* 0x08 */
    f32 sampleRate;          /* 0x0C of the sample data, Hz */
    AXART_ART* articulators; /* 0x10 */
} AXART_SOUND;

/* built-in LFO waveforms (64 samples each) */
#define AXART_SINE_SAMPLES 64
#define AXART_SQUARE_SAMPLES 64
#define AXART_SAW_SAMPLES 64
#define AXART_REVSAW_SAMPLES 64
#define AXART_TRIANGLE_SAMPLES 64
#define AXART_NOISE_SAMPLES 64
extern f32 AXARTSine[AXART_SINE_SAMPLES];
extern f32 AXARTSquare[AXART_SQUARE_SAMPLES];
extern f32 AXARTSaw[AXART_SAW_SAMPLES];
extern f32 AXARTReverseSaw[AXART_REVSAW_SAMPLES];
extern f32 AXARTTriangle[AXART_TRIANGLE_SAMPLES];
extern f32 AXARTNoise[AXART_NOISE_SAMPLES];

void AXARTInit(void);
void AXARTQuit(void);
void AXARTServiceSounds(void);
void AXARTServiceSound(AXART_SOUND* sound);
void AXARTInitSound(AXART_SOUND* sound, AXVPB* voice, u32 sampleRate);
void AXARTAddSound(AXART_SOUND* sound);
void AXARTRemoveSound(AXART_SOUND* sound);
void AXARTAddArticulator(AXART_SOUND* sound, AXART_ART* articulator);

void AXARTInitLfo(AXART_LFO* lfo, f32* samples, u32 length, f32 delta);
void AXARTLfo(AXART_LFO* lfo);
void AXARTPitchEnv(AXART_PITCH_ENV* articulator);
void AXARTVolumeEnv(AXART_VOLUME_ENV* articulator);
void AXART3D(AXART_3D* articulator);

void AXARTInitArt3D(AXART_3D* articulator);
void AXARTInitArtPanning(AXART_PANNING* articulator);
void AXARTInitArtItd(AXART_ITD* articulator);
void AXARTInitArtSrctype(AXART_SRC* articulator);
void AXARTInitArtPitch(AXART_PITCH* articulator);
void AXARTInitArtPitchEnv(AXART_PITCH_ENV* articulator);
void AXARTInitArtPitchMod(AXART_PITCH_MOD* articulator);
void AXARTInitArtVolume(AXART_VOLUME* articulator);
void AXARTInitArtAuxAVolume(AXART_AUXA_VOLUME* articulator);
void AXARTInitArtAuxBVolume(AXART_AUXB_VOLUME* articulator);
void AXARTInitArtVolumeEnv(AXART_VOLUME_ENV* articulator);
void AXARTInitArtAuxAVolumeEnv(AXART_AUXA_VOLUME_ENV* articulator);
void AXARTInitArtAuxBVolumeEnv(AXART_AUXB_VOLUME_ENV* articulator);
void AXARTInitArtVolumeMod(AXART_VOLUME_MOD* articulator);
void AXARTInitArtAuxAVolumeMod(AXART_AUXA_VOLUME_MOD* articulator);
void AXARTInitArtAuxBVolumeMod(AXART_AUXB_VOLUME_MOD* articulator);

f32 AXARTCents(s32 cents); /* pitch ratio 2^(cents / 1200) */
void AXARTSet3DDistanceScale(f32 scale);
void AXARTSet3DDopplerScale(f32 scale);

DOLPHIN_EXTERN_C_END

#endif
