/* AX: the console's voice / mixing library. Natively the parameter blocks are mixed by the platform
 * layer (src/port/audio) instead of the DSP; see docs/AUDIO.md.
 *
 * Structure layouts follow the console library (field names and order); the console offsets of the
 * fields the game touches directly are given in comments so decompiled code can be mapped to names.
 * Deviations from the console library:
 *  - AXVPB.next/prev/next1/callback/itdBuffer are native pointers (the struct is larger on 64-bit).
 *  - Voices are mixed at 32 kHz in 5 ms frames (160 samples) like the console, then resampled to the
 *    host device; the DSP's per-millisecond parameter update list (AXPBUPDATE) is applied once per
 *    frame.
 *  - The "sync" flags are kept for compatibility but the native mixer reads the parameter block
 *    directly every frame, so a change takes effect at the next frame whether or not a flag is set.
 */
#ifndef DOLPHIN_AX_H
#define DOLPHIN_AX_H

#include "dolphin/os.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

/* ---- parameter block (one per voice) --------------------------------------------------------- */

typedef struct _AXPBMIX {
    u16 vL;          /* volumes: 0x8000 = 1.0 (unsigned 1.15) */
    u16 vDeltaL;     /* per-sample ramp (signed) */
    u16 vR;
    u16 vDeltaR;
    u16 vAuxAL;
    u16 vDeltaAuxAL;
    u16 vAuxAR;
    u16 vDeltaAuxAR;
    u16 vAuxBL;
    u16 vDeltaAuxBL;
    u16 vAuxBR;
    u16 vDeltaAuxBR;
    u16 vAuxBS;
    u16 vDeltaAuxBS;
    u16 vS;
    u16 vDeltaS;
    u16 vAuxAS;
    u16 vDeltaAuxAS;
} AXPBMIX;

typedef struct _AXPBITD {
    u16 flag; /* AX_PB_ITD_ON / OFF */
    u16 bufferHi;
    u16 bufferLo;
    u16 shiftL;
    u16 shiftR;
    u16 targetShiftL;
    u16 targetShiftR;
} AXPBITD;

typedef struct _AXPBUPDATE {
    u16 updNum[5];
    u16 dataHi;
    u16 dataLo;
} AXPBUPDATE;

typedef struct _AXPBDPOP {
    s16 aL;
    s16 aAuxAL;
    s16 aAuxBL;
    s16 aR;
    s16 aAuxAR;
    s16 aAuxBR;
    s16 aS;
    s16 aAuxAS;
    s16 aAuxBS;
} AXPBDPOP;

typedef struct _AXPBVE {
    u16 currentVolume; /* 0x8000 = 1.0 */
    s16 currentDelta;  /* per-sample ramp */
} AXPBVE;

typedef struct _AXPBFIR {
    u16 numCoefs;
    u16 coefsHi;
    u16 coefsLo;
} AXPBFIR;

typedef struct _AXPBADDR {
    u16 loopFlag; /* AXPBADDR_LOOP_ON / OFF */
    u16 format;   /* AX_PB_FORMAT_* */
    u16 loopAddressHi; /* addresses: ARAM, in samples of the format (nibbles for ADPCM) */
    u16 loopAddressLo;
    u16 endAddressHi;
    u16 endAddressLo;
    u16 currentAddressHi;
    u16 currentAddressLo;
} AXPBADDR;

typedef struct _AXPBADPCM {
    u16 a[8][2]; /* predictor coefficients (signed 4.11) */
    u16 gain;
    u16 pred_scale;
    u16 yn1;
    u16 yn2;
} AXPBADPCM;

typedef struct _AXPBSRC {
    u16 ratioHi; /* ratio 16.16: input samples per output sample */
    u16 ratioLo;
    u16 currentAddressFrac;
    u16 last_samples[4];
} AXPBSRC;

typedef struct _AXPBADPCMLOOP {
    u16 loop_pred_scale;
    u16 loop_yn1;
    u16 loop_yn2;
} AXPBADPCMLOOP;

typedef struct _AXPBLPF {
    u16 on;
    u16 yn1;
    u16 a0;
    u16 b0;
} AXPBLPF;

typedef struct _AXPB {
    u16 nextHi;         /* 0x00 */
    u16 nextLo;         /* 0x02 */
    u16 currHi;         /* 0x04 */
    u16 currLo;         /* 0x06 */
    u16 srcSelect;      /* 0x08 AX_PB_SRCSEL_* */
    u16 coefSelect;     /* 0x0A AX_PB_COEFSEL_* */
    u16 mixerCtrl;      /* 0x0C AX_PB_MIXCTRL_* */
    u16 state;          /* 0x0E AX_PB_STATE_*; the sound driver polls it to see a voice end */
    u16 type;           /* 0x10 AX_PB_TYPE_* */
    AXPBMIX mix;        /* 0x12 */
    AXPBITD itd;        /* 0x36 */
    AXPBUPDATE update;  /* 0x44 */
    AXPBDPOP dpop;      /* 0x52 */
    AXPBVE ve;          /* 0x64 */
    AXPBFIR fir;        /* 0x68 */
    AXPBADDR addr;      /* 0x6E */
    AXPBADPCM adpcm;    /* 0x7E */
    AXPBSRC src;        /* 0xA6 */
    AXPBADPCMLOOP adpcmLoop; /* 0xB4 */
    AXPBLPF lpf;        /* 0xBA */
    u16 pad[25];        /* 0xC2 .. 0xEC */
} AXPB;

/* ---- voice ----------------------------------------------------------------------------------- */

typedef struct _AXVPB AXVPB;
typedef void (*AXVoiceCallback)(void* vpb);

#define AX_MAX_VOICES 64

struct _AXVPB {
    void* next;               /* 0x00 priority stack links (library private) */
    void* prev;               /* 0x04 */
    void* next1;              /* 0x08 */
    u32 priority;             /* 0x0C 0 = free, 1 = lowest .. 31 = highest */
    AXVoiceCallback callback; /* 0x10 called when the voice is taken away from its owner */
    u32 userContext;          /* 0x14 */
    u32 index;                /* 0x18 0..63 */
    u32 sync;                 /* 0x1C AX_SYNC_* (informational natively) */
    u32 depop;                /* 0x20 */
    u32 updateMS;             /* 0x24 per-millisecond update list (library private) */
    u32 updateCounter;        /* 0x28 */
    u32 updateTotal;          /* 0x2C */
    u16* updateWrite;         /* 0x30 */
    u16 updateData[128];      /* 0x34 */
    void* itdBuffer;          /* 0x134 */
    AXPB pb;                  /* 0x138 on the console */
};

/* ---- constants ------------------------------------------------------------------------------- */

#define AX_PRIORITY_STACKS 32
#define AX_PRIORITY_NODROP 31
#define AX_PRIORITY_LOWEST 1
#define AX_PRIORITY_FREE 0

#define AX_SAMPLE_RATE 32000
#define AX_IN_SAMPLES_PER_MS 32
#define AX_IN_SAMPLES_PER_FRAME 160
#define AX_MS_PER_FRAME 5

#define AX_DSP_SLAVE_LENGTH 0x2000 /* unused natively */

#define AX_MODE_STEREO 0
#define AX_MODE_SURROUND 1
#define AX_MODE_DPL2 2

#define AX_SRC_TYPE_NONE 0
#define AX_SRC_TYPE_LINEAR 1
#define AX_SRC_TYPE_4TAP_8K 2
#define AX_SRC_TYPE_4TAP_12K 3
#define AX_SRC_TYPE_4TAP_16K 4

#define AX_PB_SRCSEL_POLYPHASE 0x0000
#define AX_PB_SRCSEL_LINEAR 0x0001
#define AX_PB_SRCSEL_NONE 0x0002

#define AX_PB_COEFSEL_8KHZ 0x0000
#define AX_PB_COEFSEL_12KHZ 0x0001
#define AX_PB_COEFSEL_16KHZ 0x0002

/* mixerCtrl bits (this SDK generation: one ramp bit for the main L/R/S volumes) */
#define AX_PB_MIXCTRL_L 0x0001
#define AX_PB_MIXCTRL_R 0x0002
#define AX_PB_MIXCTRL_S 0x0004
#define AX_PB_MIXCTRL_RAMP 0x0008 /* main L/R/S volumes ramp by their deltas */
#define AX_PB_MIXCTRL_A_L 0x0010
#define AX_PB_MIXCTRL_A_R 0x0020
#define AX_PB_MIXCTRL_A_LR_RAMP 0x0040
#define AX_PB_MIXCTRL_A_S 0x0080
#define AX_PB_MIXCTRL_A_S_RAMP 0x0100
#define AX_PB_MIXCTRL_B_L 0x0200
#define AX_PB_MIXCTRL_B_R 0x0400
#define AX_PB_MIXCTRL_B_LR_RAMP 0x0800
#define AX_PB_MIXCTRL_B_S 0x1000
#define AX_PB_MIXCTRL_B_S_RAMP 0x2000
#define AX_PB_MIXCTRL_B_DPL2 0x4000 /* aux B L/R of this voice carry the rear channels (Dolby Pro Logic II) */

#define AX_PB_STATE_STOP 0x0000
#define AX_PB_STATE_RUN 0x0001

#define AX_PB_TYPE_NORMAL 0x0000
#define AX_PB_TYPE_STREAM 0x0001 /* loops keep the ADPCM history instead of reloading it */

#define AX_PB_ITD_OFF 0x0000
#define AX_PB_ITD_ON 0x0001

#define AXPBADDR_LOOP_OFF 0
#define AXPBADDR_LOOP_ON 1

#define AX_PB_FORMAT_ADPCM 0x0000
#define AX_PB_FORMAT_PCM16 0x000A
#define AX_PB_FORMAT_PCM8 0x0019

#define AX_PB_LPF_OFF 0x0000
#define AX_PB_LPF_ON 0x0001

#define AX_SYNC_USER_SRCSELECT 0x00000001
#define AX_SYNC_USER_MIXCTRL 0x00000002
#define AX_SYNC_USER_STATE 0x00000004
#define AX_SYNC_USER_TYPE 0x00000008
#define AX_SYNC_USER_MIX 0x00000010
#define AX_SYNC_USER_ITD 0x00000020
#define AX_SYNC_USER_ITDTARGET 0x00000040
#define AX_SYNC_USER_UPDATE 0x00000080
#define AX_SYNC_USER_DPOP 0x00000100
#define AX_SYNC_USER_VE 0x00000200
#define AX_SYNC_USER_VEDELTA 0x00000400
#define AX_SYNC_USER_FIR 0x00000800
#define AX_SYNC_USER_ADDR 0x00001000
#define AX_SYNC_USER_LOOP 0x00002000
#define AX_SYNC_USER_LOOPADDR 0x00004000
#define AX_SYNC_USER_ENDADDR 0x00008000
#define AX_SYNC_USER_CURRADDR 0x00010000
#define AX_SYNC_USER_ADPCM 0x00020000
#define AX_SYNC_USER_SRC 0x00040000
#define AX_SYNC_USER_SRCRATIO 0x00080000
#define AX_SYNC_USER_ADPCMLOOP 0x00100000
#define AX_SYNC_USER_LPF 0x00200000
#define AX_SYNC_USER_LPF_COEF 0x00400000
#define AX_SYNC_USER_ALLPARAMS 0x80000000

/* ---- aux effects ----------------------------------------------------------------------------- */

/* `data` points to three s32 buffer pointers (left, right, surround), each AX_IN_SAMPLES_PER_FRAME
 * long, that the callback processes in place (see AXFX_BUFFERUPDATE in dolphin/axfx.h). */
typedef void (*AXAuxCallback)(void* data, void* context);
typedef void (*AXUserCallback)(void);

/* ---- profiling ------------------------------------------------------------------------------- */

typedef struct _AXPROFILE {
    OSTime axFrameStart;
    OSTime auxProcessingStart;
    OSTime auxProcessingEnd;
    OSTime userCallbackStart;
    OSTime userCallbackEnd;
    OSTime axFrameEnd;
    u32 axNumVoices;
} AXPROFILE;

/* ---- functions ------------------------------------------------------------------------------- */

void AXInit(void);
void AXQuit(void);

AXVPB* AXAcquireVoice(u32 priority, AXVoiceCallback callback, u32 userContext);
void AXFreeVoice(AXVPB* vpb);
void AXSetVoicePriority(AXVPB* vpb, u32 priority);

void AXRegisterCallback(AXUserCallback callback); /* called at the start of every 5 ms frame */
void AXRegisterAuxACallback(AXAuxCallback callback, void* context);
void AXRegisterAuxBCallback(AXAuxCallback callback, void* context);
void AXGetAuxACallback(AXAuxCallback* callback, void** context);
void AXGetAuxBCallback(AXAuxCallback* callback, void** context);

void AXSetMode(u32 mode); /* AX_MODE_* */
u32 AXGetMode(void);

void AXSetVoiceSrcType(AXVPB* vpb, u32 type); /* AX_SRC_TYPE_* */
void AXSetVoiceState(AXVPB* vpb, u16 state);
void AXSetVoiceType(AXVPB* vpb, u16 type);
void AXSetVoiceMix(AXVPB* vpb, const AXPBMIX* mix);
void AXSetVoiceItdOn(AXVPB* vpb);
void AXSetVoiceItdTarget(AXVPB* vpb, u16 lShift, u16 rShift);
void AXSetVoiceDpop(AXVPB* vpb, const AXPBDPOP* dpop);
void AXSetVoiceVe(AXVPB* vpb, const AXPBVE* ve);
void AXSetVoiceVeDelta(AXVPB* vpb, s16 delta);
void AXSetVoiceAddr(AXVPB* vpb, const AXPBADDR* addr);
void AXSetVoiceLoop(AXVPB* vpb, u16 loop);
void AXSetVoiceLoopAddr(AXVPB* vpb, u32 address);
void AXSetVoiceEndAddr(AXVPB* vpb, u32 address);
void AXSetVoiceCurrentAddr(AXVPB* vpb, u32 address);
void AXSetVoiceAdpcm(AXVPB* vpb, const AXPBADPCM* adpcm);
void AXSetVoiceSrc(AXVPB* vpb, const AXPBSRC* src);
void AXSetVoiceSrcRatio(AXVPB* vpb, f32 ratio); /* clamped to 4.0 */
void AXSetVoiceAdpcmLoop(AXVPB* vpb, const AXPBADPCMLOOP* adpcmloop);
void AXSetVoiceLpf(AXVPB* vpb, const AXPBLPF* lpf);
void AXSetVoiceLpfCoefs(AXVPB* vpb, u16 a0, u16 b0);

void AXInitProfile(AXPROFILE* profile, u32 maxProfiles);
u32 AXGetProfile(void);

/* Console 0x80020724: called once by the sound initialisation; clears 19 flag bytes that nothing
 * in this game reads. A no-op natively (name not known). */
void AXUnknownClearFlags(void);

DOLPHIN_EXTERN_C_END

#endif
