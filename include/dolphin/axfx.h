/* AXFX: aux-bus effects (reverb, chorus, delay) run by the AX aux callbacks.
 *
 * The parameter fields (after the work area) keep the console names, order and meaning; their
 * console offsets are given in comments. The work areas have the console's fields in the console's
 * order (offsets in comments) and the effects run the console library's algorithms (main.dol
 * 0x80023684-0x80025D50), including its quirks; see src/port/audio/axfx.cpp. Natively the delay
 * lines count in samples (the console counts their positions and lengths in bytes). Delay lines
 * are allocated through the AXFXSetHooks allocator like on the console, with the same sizes.
 */
#ifndef DOLPHIN_AXFX_H
#define DOLPHIN_AXFX_H

#include "dolphin/ax.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

typedef void* (*AXFXAllocFunc)(u32 size);
typedef void (*AXFXFreeFunc)(void* ptr);

void AXFXSetHooks(AXFXAllocFunc alloc, AXFXFreeFunc free);
void AXFXGetHooks(AXFXAllocFunc* alloc, AXFXFreeFunc* free);

/* what an aux callback receives as `data` */
typedef struct AXFX_BUFFERUPDATE {
    s32* left;
    s32* right;
    s32* surround;
} AXFX_BUFFERUPDATE;

/* ---- reverb (shared delay-line type) --------------------------------------------------------- */

typedef struct AXFX_REVERB_DELAYLINE {
    s32 inPoint;    /* 0x00 write position (samples; bytes on the console) */
    s32 outPoint;   /* 0x04 read position */
    s32 length;     /* 0x08 line length: the delay + 2 */
    f32* inputs;    /* 0x0C */
    f32 lastOutput; /* 0x10 the value read in the previous step */
} AXFX_REVERB_DELAYLINE;

typedef AXFX_REVERB_DELAYLINE AXFX_REVSTD_DELAYLINE;
typedef AXFX_REVERB_DELAYLINE AXFX_REVHI_DELAYLINE;

/* ---- standard reverb: per channel 2 combs + 2 all-passes ------------------------------------- */

typedef struct AXFX_REVSTD_WORK {
    AXFX_REVSTD_DELAYLINE AP[6]; /* 0x000 two per channel */
    AXFX_REVSTD_DELAYLINE C[6];  /* 0x078 two per channel */
    f32 allPassCoeff;            /* 0x0F0 coloration */
    f32 combCoef[6];             /* 0x0F4 */
    f32 lpLastout[3];            /* 0x10C damping low-pass state per channel */
    f32 level;                   /* 0x118 mix */
    f32 damping;                 /* 0x11C 1 - (0.05 + 0.8 * damping) */
    s32 preDelayTime;            /* 0x120 samples */
    f32* preDelayLine[3];        /* 0x124 */
    f32* preDelayPtr[3];         /* 0x130 */
} AXFX_REVSTD_WORK;

typedef struct AXFX_REVERBSTD {
    AXFX_REVSTD_WORK rv;
    u8 tempDisableFX; /* 0x13C */
    f32 coloration;   /* 0x140 all-pass coefficient, 0..1 */
    f32 mix;          /* 0x144 wet level, 0..1 */
    f32 time;         /* 0x148 decay time in seconds (0.01..10) */
    f32 damping;      /* 0x14C high-frequency damping, 0..1 */
    f32 preDelay;     /* 0x150 seconds (0..0.1) */
} AXFX_REVERBSTD;

BOOL AXFXReverbStdInit(AXFX_REVERBSTD* rev);
BOOL AXFXReverbStdShutdown(AXFX_REVERBSTD* rev);
BOOL AXFXReverbStdSettings(AXFX_REVERBSTD* rev);
void AXFXReverbStdCallback(void* data, void* context); /* context = AXFX_REVERBSTD* */

/* ---- high-quality reverb: per channel 3 combs + 3 all-passes, crosstalk ---------------------- */

typedef struct AXFX_REVHI_WORK {
    AXFX_REVHI_DELAYLINE AP[9]; /* 0x000 three per channel */
    AXFX_REVHI_DELAYLINE C[9];  /* 0x0B4 three per channel */
    f32 allPassCoeff;           /* 0x168 coloration */
    f32 combCoef[9];            /* 0x16C */
    f32 lpLastout[3];           /* 0x190 damping low-pass state per channel */
    f32 level;                  /* 0x19C mix */
    f32 damping;                /* 0x1A0 1 - (0.05 + 0.8 * damping) */
    s32 preDelayTime;           /* 0x1A4 samples */
    f32 crosstalk;              /* 0x1A8 */
    f32* preDelayLine[3];       /* 0x1AC */
    f32* preDelayPtr[3];        /* 0x1B8 */
} AXFX_REVHI_WORK;

typedef struct AXFX_REVERBHI {
    AXFX_REVHI_WORK rv;
    u8 tempDisableFX; /* 0x1C4 */
    f32 coloration;   /* 0x1C8 */
    f32 mix;          /* 0x1CC */
    f32 time;         /* 0x1D0 */
    f32 damping;      /* 0x1D4 */
    f32 preDelay;     /* 0x1D8 */
    f32 crosstalk;    /* 0x1DC 0..1 */
} AXFX_REVERBHI;

BOOL AXFXReverbHiInit(AXFX_REVERBHI* rev);
BOOL AXFXReverbHiShutdown(AXFX_REVERBHI* rev);
BOOL AXFXReverbHiSettings(AXFX_REVERBHI* rev);
void AXFXReverbHiCallback(void* data, void* context); /* context = AXFX_REVERBHI* */

/* ---- chorus ---------------------------------------------------------------------------------- */

typedef struct AXFX_CHORUS_SRCINFO {
    s32* dest;    /* 0x00 output (the aux buffer) */
    s32* smpBase; /* 0x04 the channel's last three frames (480 samples) */
    s32* old;     /* 0x08 the three samples before the window */
    u32 posLo;    /* 0x0C read position: fraction */
    u32 posHi;    /* 0x10 read position: sample in smpBase */
    u32 pitchLo;  /* 0x14 step: fraction */
    u32 pitchHi;  /* 0x18 step: whole samples (0 or 1) */
    u32 trigger;  /* 0x1C 480: posHi wraps here ... */
    u32 target;   /* 0x20 ... to 0 */
} AXFX_CHORUS_SRCINFO;

typedef struct AXFX_CHORUS_WORK {
    s32* lastLeft[3];           /* 0x00 the last three frames of each channel (one 0x1680-byte block) */
    s32* lastRight[3];          /* 0x0C */
    s32* lastSur[3];            /* 0x18 */
    u8 currentLast;             /* 0x24 frame slot written last */
    s32 oldLeft[4];             /* 0x28 */
    s32 oldRight[4];            /* 0x38 */
    s32 oldSur[4];              /* 0x48 */
    u32 currentPosLo;           /* 0x58 */
    u32 currentPosHi;           /* 0x5C */
    s32 pitchOffset;            /* 0x60 16.16 deviation of the read step from 1 */
    u32 pitchOffsetPeriodCount; /* 0x64 frames until pitchOffset changes sign */
    u32 pitchOffsetPeriod;      /* 0x68 */
    AXFX_CHORUS_SRCINFO src;    /* 0x6C */
} AXFX_CHORUS_WORK;

typedef struct AXFX_CHORUS {
    AXFX_CHORUS_WORK work;
    u32 baseDelay; /* 0x90 ms (5..15) */
    u32 variation; /* 0x94 ms (0..5) */
    u32 period;    /* 0x98 ms (500..10000) */
    /* the console takes the three values as they are (no range checks) */
} AXFX_CHORUS;

BOOL AXFXChorusInit(AXFX_CHORUS* c);
BOOL AXFXChorusShutdown(AXFX_CHORUS* c);
BOOL AXFXChorusSettings(AXFX_CHORUS* c);
void AXFXChorusCallback(void* data, void* context); /* context = AXFX_CHORUS* */

/* ---- delay ----------------------------------------------------------------------------------- */

typedef struct AXFX_DELAY {
    u32 currentSize[3];
    u32 currentPos[3];
    u32 currentFeedback[3];
    u32 currentOutput[3];
    s32* left;
    s32* right;
    s32* sur;
    u32 delay[3];    /* 0x3C ms per channel (L, R, S) */
    u32 feedback[3]; /* 0x48 percent */
    u32 output[3];   /* 0x54 percent */
} AXFX_DELAY;

BOOL AXFXDelayInit(AXFX_DELAY* delay);
BOOL AXFXDelayShutdown(AXFX_DELAY* delay);
BOOL AXFXDelaySettings(AXFX_DELAY* delay);
void AXFXDelayCallback(void* data, void* context); /* context = AXFX_DELAY* */

DOLPHIN_EXTERN_C_END

#endif
