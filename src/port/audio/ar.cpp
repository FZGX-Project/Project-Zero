// AR / ARQ / AI natively: ARAM is a host buffer, DMA is memcpy, completions arrive at safe points.
#include <cstring>
#include <memory>

#include "audio_port.h"
#include "dolphin/ai.h"
#include "dolphin/ar.h"
#include "dolphin/arq.h"
#include "dolphin/os.h"
#include "port.h"

namespace fzgx::port::audio::detail {

uint8_t* aram() {
  static std::unique_ptr<uint8_t[]> buf(new uint8_t[AR_ARAM_SIZE]());
  return buf.get();
}

}  // namespace fzgx::port::audio::detail

using fzgx::port::audio::detail::aram;

namespace {

bool g_ar_init = false;
u32* g_stack = nullptr;  // block sizes, one per ARAlloc (console semantics: a stack of allocations)
u32 g_stack_cap = 0;
u32 g_stack_count = 0;
u32 g_top = AR_ARAM_RESERVED;
ARCallback g_ar_callback = nullptr;

bool g_arq_init = false;
u32 g_chunk_size = ARQ_CHUNK_SIZE_DEFAULT;

bool g_ai_init = false;
AIDCallback g_ai_callback = nullptr;
u32 g_dsp_rate = AI_SAMPLERATE_32KHZ;
u8 g_stream_vol_l = 0, g_stream_vol_r = 0;

void copy(u32 type, uintptr_t mainmem, u32 aram_addr, u32 length) {
  if (aram_addr >= AR_ARAM_SIZE) return;
  if (length > AR_ARAM_SIZE - aram_addr) length = AR_ARAM_SIZE - aram_addr;
  void* mram = reinterpret_cast<void*>(mainmem);
  if (!mram || !length) return;
  if (type == ARAM_DIR_MRAM_TO_ARAM)
    std::memcpy(aram() + aram_addr, mram, length);
  else
    std::memcpy(mram, aram() + aram_addr, length);
}

}  // namespace

extern "C" {

// ---- AR ------------------------------------------------------------------------------------------

u32 ARInit(u32* stack_index_addr, u32 num_entries) {
  if (g_ar_init) return AR_ARAM_RESERVED;
  g_stack = stack_index_addr;
  g_stack_cap = num_entries;
  g_stack_count = 0;
  g_top = AR_ARAM_RESERVED;
  g_ar_init = true;
  return AR_ARAM_RESERVED;
}

void ARReset(void) { g_ar_init = false; }
BOOL ARCheckInit(void) { return g_ar_init; }

u32 ARAlloc(u32 length) {
  const BOOL level = OSDisableInterrupts();
  u32 addr = g_top;
  if (length > AR_ARAM_SIZE - g_top) {
    fzgx::port::log("ARAlloc: out of ARAM (0x%x requested, 0x%x free)\n", length, AR_ARAM_SIZE - g_top);
    addr = 0;
  } else {
    g_top += length;
    if (g_stack && g_stack_count < g_stack_cap) g_stack[g_stack_count] = length;
    g_stack_count++;
  }
  OSRestoreInterrupts(level);
  return addr;
}

u32 ARFree(u32* length) {
  const BOOL level = OSDisableInterrupts();
  if (g_stack_count > 0) {
    g_stack_count--;
    const u32 size = (g_stack && g_stack_count < g_stack_cap) ? g_stack[g_stack_count] : 0;
    if (length) *length = size;
    g_top -= size;
  } else if (length) {
    *length = 0;
  }
  const u32 top = g_top;
  OSRestoreInterrupts(level);
  return top;
}

u32 ARGetBaseAddress(void) { return AR_ARAM_RESERVED; }
u32 ARGetSize(void) { return AR_ARAM_SIZE; }
u32 ARGetInternalSize(void) { return AR_ARAM_SIZE; }

ARCallback ARRegisterDMACallback(ARCallback callback) {
  ARCallback old = g_ar_callback;
  g_ar_callback = callback;
  return old;
}

u32 ARGetDMAStatus(void) {
  fzgx::port::safe_point();
  return 0;
}

void ARStartDMA(u32 type, uintptr_t mainmem_addr, u32 aram_addr, u32 length) {
  copy(type, mainmem_addr, aram_addr, length);
  if (ARCallback cb = g_ar_callback) fzgx::port::post_event([cb] { cb(); });
}

u8* ARGetHostBuffer(void) { return aram(); }

// ---- ARQ -----------------------------------------------------------------------------------------

void ARQInit(void) {
  g_arq_init = true;
  g_chunk_size = ARQ_CHUNK_SIZE_DEFAULT;
}
void ARQReset(void) { g_arq_init = false; }
BOOL ARQCheckInit(void) { return g_arq_init; }

void ARQPostRequest(ARQRequest* request, u32 owner, u32 type, u32 priority, uintptr_t source, uintptr_t dest,
                    u32 length, ARQCallback callback) {
  request->next = nullptr;
  request->owner = owner;
  request->type = type;
  request->priority = priority;
  request->source = source;
  request->dest = dest;
  request->length = length;
  request->callback = callback;
  if (type == ARQ_TYPE_MRAM_TO_ARAM)
    copy(type, source, static_cast<u32>(dest), length);
  else
    copy(type, dest, static_cast<u32>(source), length);
  if (callback) fzgx::port::post_event([request, callback] { callback(request); });
}

void ARQRemoveRequest(ARQRequest*) {}      // requests complete when posted
void ARQRemoveOwnerRequest(u32) {}
void ARQFlushQueue(void) {}
void ARQSetChunkSize(u32 size) { g_chunk_size = (size & 31u) ? (size & ~31u) + 32u : size; }
u32 ARQGetChunkSize(void) { return g_chunk_size; }

// ---- AI ------------------------------------------------------------------------------------------

void AIInit(u8*) {
  g_ai_init = true;
  fzgx::port::audio::detail::ensure_service();
}
void AIReset(void) { g_ai_init = false; }
BOOL AICheckInit(void) { return g_ai_init; }
AIDCallback AIRegisterDMACallback(AIDCallback callback) {
  AIDCallback old = g_ai_callback;
  g_ai_callback = callback;
  return old;
}
void AIInitDMA(void*, u32) {}
void AIStartDMA(void) {}
void AIStopDMA(void) {}
u32 AIGetDMABytesLeft(void) { return 0; }
void AISetDSPSampleRate(u32 rate) { g_dsp_rate = rate; }
u32 AIGetDSPSampleRate(void) { return g_dsp_rate; }
void AISetStreamVolLeft(u8 volume) { g_stream_vol_l = volume; }
u8 AIGetStreamVolLeft(void) { return g_stream_vol_l; }
void AISetStreamVolRight(u8 volume) { g_stream_vol_r = volume; }
u8 AIGetStreamVolRight(void) { return g_stream_vol_r; }

}  // extern "C"

namespace fzgx::port::audio::detail {

void aram_usage(uint32_t& bytes, uint32_t& blocks) {
  bytes = g_top - AR_ARAM_RESERVED;
  blocks = g_stack_count;
}

}  // namespace fzgx::port::audio::detail
