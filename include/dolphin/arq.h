/* ARQ: queued ARAM DMA with completion callbacks. Natively the copy is done when the request is
 * posted and the callback runs at the next safe point (as the console DMA interrupt would).
 * Deviation: source/dest are uintptr_t (main-memory side is a native pointer, ARAM side an ARAM
 * offset) and the callback receives the request pointer instead of its u32 address. */
#ifndef DOLPHIN_ARQ_H
#define DOLPHIN_ARQ_H

#include "dolphin/ar.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define ARQ_DMA_ALIGNMENT 32
#define ARQ_CHUNK_SIZE_DEFAULT 4096

#define ARQ_TYPE_MRAM_TO_ARAM ARAM_DIR_MRAM_TO_ARAM
#define ARQ_TYPE_ARAM_TO_MRAM ARAM_DIR_ARAM_TO_MRAM

#define ARQ_PRIORITY_LOW 0
#define ARQ_PRIORITY_HIGH 1

typedef struct ARQRequest ARQRequest;
typedef void (*ARQCallback)(ARQRequest* request);

struct ARQRequest {
    ARQRequest* next;
    u32 owner;
    u32 type;     /* ARQ_TYPE_* */
    u32 priority; /* ARQ_PRIORITY_* */
    uintptr_t source;
    uintptr_t dest;
    u32 length;
    ARQCallback callback;
};

void ARQInit(void);
void ARQReset(void);
void ARQPostRequest(ARQRequest* request, u32 owner, u32 type, u32 priority, uintptr_t source, uintptr_t dest,
                    u32 length, ARQCallback callback);
void ARQRemoveRequest(ARQRequest* request);
void ARQRemoveOwnerRequest(u32 owner);
void ARQFlushQueue(void);
void ARQSetChunkSize(u32 size);
u32 ARQGetChunkSize(void);
BOOL ARQCheckInit(void);

DOLPHIN_EXTERN_C_END

#endif
