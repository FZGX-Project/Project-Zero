/* AR: auxiliary RAM (16 MB sound memory). Natively ARAM is a host buffer; ARAM addresses stay
 * 32-bit offsets into it. Main-memory addresses are native pointers passed as uintptr_t (the console
 * library took u32 physical addresses). DMA is a memcpy that has completed when ARStartDMA returns. */
#ifndef DOLPHIN_AR_H
#define DOLPHIN_AR_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define ARAM_DIR_MRAM_TO_ARAM 0x00
#define ARAM_DIR_ARAM_TO_MRAM 0x01

#define AR_ARAM_SIZE 0x01000000u  /* 16 MB */
#define AR_ARAM_RESERVED 0x4000u  /* the console OS kept the first 16 KB; ARInit returns this */

typedef void (*ARCallback)(void);

u32 ARInit(u32* stack_index_addr, u32 num_entries);
void ARReset(void);
BOOL ARCheckInit(void);
u32 ARAlloc(u32 length);
u32 ARFree(u32* length);
u32 ARGetBaseAddress(void);
u32 ARGetSize(void);
u32 ARGetInternalSize(void);

ARCallback ARRegisterDMACallback(ARCallback callback);
u32 ARGetDMAStatus(void); /* 0: idle (always natively) */
void ARStartDMA(u32 type, uintptr_t mainmem_addr, u32 aram_addr, u32 length);

/* Native access for the platform layer and tools (not console API). */
u8* ARGetHostBuffer(void);

DOLPHIN_EXTERN_C_END

#endif
