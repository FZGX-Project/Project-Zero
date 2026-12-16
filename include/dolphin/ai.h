/* AI: audio interface. Natively the host audio device is driven by the AX mixer (src/port/audio);
 * these calls keep their console meaning where it still applies. The game only calls AIInit. */
#ifndef DOLPHIN_AI_H
#define DOLPHIN_AI_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

typedef void (*AIDCallback)(void);

#define AI_SAMPLERATE_32KHZ 0
#define AI_SAMPLERATE_48KHZ 1

void AIInit(u8* stack);
void AIReset(void);
BOOL AICheckInit(void);

AIDCallback AIRegisterDMACallback(AIDCallback callback); /* stored; never called natively */
void AIInitDMA(void* start_addr, u32 length);            /* ignored natively */
void AIStartDMA(void);
void AIStopDMA(void);
u32 AIGetDMABytesLeft(void);

void AISetDSPSampleRate(u32 rate);
u32 AIGetDSPSampleRate(void);

/* DVD audio streaming (not used by this game): volumes are stored and reported back. */
void AISetStreamVolLeft(u8 volume);
u8 AIGetStreamVolLeft(void);
void AISetStreamVolRight(u8 volume);
u8 AIGetStreamVolRight(void);

DOLPHIN_EXTERN_C_END

#endif
