/* MIX: per-voice mixing levels (input, fader, pan, surround pan, aux sends) on top of AX.
 * Levels are in 0.1 dB units (0 = unity, -960 = silence, +60 maximum). MIXUpdateSettings (called
 * from the AX frame callback) turns them into AXPB mix volumes with a one-frame ramp, like the
 * console library. */
#ifndef DOLPHIN_MIX_H
#define DOLPHIN_MIX_H

#include "dolphin/ax.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define MIX_SOUND_MODE_MONO 0
#define MIX_SOUND_MODE_STEREO 1
#define MIX_SOUND_MODE_SURROUND 2
#define MIX_SOUND_MODE_DPL2 3

/* channel mode flags (MIXInitChannel `mode`) */
#define MIX_MODE_AUXA_PREFADER 0x00000001
#define MIX_MODE_AUXB_PREFADER 0x00000002
#define MIX_MODE_MUTE 0x00000004

#define MIX_VOLUME_MIN (-960)
#define MIX_VOLUME_MAX 60

void MIXInit(void);
void MIXQuit(void);
void MIXSetSoundMode(u32 mode);
u32 MIXGetSoundMode(void);

void MIXInitChannel(AXVPB* axvpb, u32 mode, int input, int auxA, int auxB, int pan, int span, int fader);
void MIXReleaseChannel(AXVPB* axvpb);
void MIXResetControls(AXVPB* p);

void MIXSetInput(AXVPB* p, int dB);
void MIXAdjustInput(AXVPB* p, int dB);
int MIXGetInput(AXVPB* p);
void MIXAuxAPostFader(AXVPB* p);
void MIXAuxAPreFader(AXVPB* p);
BOOL MIXAuxAIsPostFader(AXVPB* p);
void MIXSetAuxA(AXVPB* p, int dB);
void MIXAdjustAuxA(AXVPB* p, int dB);
int MIXGetAuxA(AXVPB* p);
void MIXAuxBPostFader(AXVPB* p);
void MIXAuxBPreFader(AXVPB* p);
BOOL MIXAuxBIsPostFader(AXVPB* p);
void MIXSetAuxB(AXVPB* p, int dB);
void MIXAdjustAuxB(AXVPB* p, int dB);
int MIXGetAuxB(AXVPB* p);
void MIXSetPan(AXVPB* p, int pan);   /* 0 = left, 64 = centre, 127 = right */
void MIXAdjustPan(AXVPB* p, int pan);
int MIXGetPan(AXVPB* p);
void MIXSetSPan(AXVPB* p, int span); /* 0 = rear, 127 = front */
void MIXAdjustSPan(AXVPB* p, int span);
int MIXGetSPan(AXVPB* p);
void MIXMute(AXVPB* p);
void MIXUnMute(AXVPB* p);
BOOL MIXIsMute(AXVPB* p);
void MIXSetFader(AXVPB* p, int dB);
void MIXAdjustFader(AXVPB* p, int dB);
int MIXGetFader(AXVPB* p);

void MIXUpdateSettings(void);

/* DVD audio stream fader in 50 steps (0 = silent, 49 = full); not used by this game. */
void MIXSetDvdStreamFader(int step);
int MIXGetDvdStreamFader(void);

DOLPHIN_EXTERN_C_END

#endif
