// AX natively: voice allocation, the parameter-block setters, and the mixer that renders one 5 ms
// frame (160 samples at 32 kHz) from the voices' parameter blocks, like the console DSP did:
// sample fetch from ARAM (DSP-ADPCM / PCM8 / PCM16, loops, end of data), sample-rate conversion,
// volume envelope, low-pass filter, ITD, nine mixing buses with volume ramps, de-pop, aux effects
// and the surround fold-down. See docs/AUDIO.md.
//
// The frame follows the command list the console's AX library (main.dol 0x8002123C) gives the DSP
// in stereo and surround mode: the buses start with the de-pop ramps (0x80022028), main L/R then
// start with the previous frame's surround bus (stereo: on both sides; surround: L inverted) and
// main S with silence, the voices are mixed, the aux returns are added (the aux buses reach the
// effect callbacks one frame after the DSP mixed them and come back one frame after that: 10 ms,
// __AXProcessAux 0x80020FA4), the compressor runs (on by default; the game never turns it off) and
// L/R are clamped to 16 bits. Dolby Pro Logic II mode is approximated.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "audio_port.h"
#include "dolphin/ax.h"
#include "dolphin/os.h"
#include "dsp_adpcm.h"
#include "port.h"

namespace fzgx::port::audio::detail {
bool ax_initialized();
}

namespace {

using fzgx::port::audio::clamp16;
using fzgx::port::audio::kAxFrame;
using fzgx::port::audio::trace;
using fzgx::port::audio::trace_on;

AXVPB g_vpb[AX_MAX_VOICES];
AXVPB* g_head[AX_PRIORITY_STACKS];  // newest voice per priority (0 = free list)
AXVPB* g_tail[AX_PRIORITY_STACKS];  // oldest voice per priority
bool g_init = false;
u32 g_mode = AX_MODE_STEREO;

AXUserCallback g_user_callback = nullptr;
AXAuxCallback g_aux_cb[2] = {nullptr, nullptr};
void* g_aux_ctx[2] = {nullptr, nullptr};

AXPROFILE* g_profile = nullptr;
u32 g_profile_max = 0, g_profile_pos = 0, g_profile_count = 0;

// Mixing buses: main L R S, aux A L R S, aux B L R S (kAxFrame samples each).
enum Bus { kL, kR, kS, kAL, kAR, kAS, kBL, kBR, kBS, kBusCount };
int32_t g_bus[kBusCount][kAxFrame];
int32_t g_depop[kBusCount];  // de-pop accumulators (sums of the stopped voices' last contributions)
int32_t g_prev_s[kAxFrame];  // main surround bus of the previous frame

// Aux returns: three frame slots per bus (A, B) and channel (L, R, S). A frame's aux buses are
// processed by the callback at once and mixed back two frames later.
int32_t g_aux_ret[2][3][3][kAxFrame];
u32 g_aux_slot = 0;

// Compressor (the DSP's, threshold 0x8000, release 10 frames): 11 attack ramps from -0.4 k dB to
// -4 dB and 10 release ramps from -0.4 (p + 1) dB to -0.4 p dB, 160 gains (1.15) each, linear in dB.
// The console reads them from a table in main.dol (0x80124800); this formula gives the same values.
constexpr int kCompAttack = 11, kCompRelease = 10;
constexpr s32 kCompThreshold = 0x8000;
u16 g_comp_table[kCompAttack + kCompRelease][kAxFrame];
u16 g_comp_pos = 0;

// Per-voice native state that has no room in the parameter block.
struct VoiceExtra {
  int16_t itd_hist[32];
  // development trace (FZGX_AUDIO_TRACE): frames rendered since the start and the peak after the envelope
  bool traced = false;
  u32 trace_frames = 0;
  s32 trace_peak = 0;
};
VoiceExtra g_extra[AX_MAX_VOICES];

// 4-tap polyphase interpolation kernels (128 phases) for the three cut-offs.
float g_poly[3][128][4];

inline AXVPB* link_next(AXVPB* v) { return static_cast<AXVPB*>(v->next); }
inline AXVPB* link_prev(AXVPB* v) { return static_cast<AXVPB*>(v->prev); }

void stack_push(u32 prio, AXVPB* v) {
  v->priority = prio;
  v->prev = nullptr;
  v->next = g_head[prio];
  if (g_head[prio])
    g_head[prio]->prev = v;
  else
    g_tail[prio] = v;
  g_head[prio] = v;
}

void stack_remove(AXVPB* v) {
  const u32 prio = v->priority;
  AXVPB* n = link_next(v);
  AXVPB* p = link_prev(v);
  if (p)
    p->next = n;
  else if (g_head[prio] == v)
    g_head[prio] = n;
  if (n)
    n->prev = p;
  else if (g_tail[prio] == v)
    g_tail[prio] = p;
  v->next = v->prev = nullptr;
}

void depop_voice(AXVPB* v) {
  const AXPBDPOP& d = v->pb.dpop;
  g_depop[kL] += d.aL;
  g_depop[kR] += d.aR;
  g_depop[kS] += d.aS;
  g_depop[kAL] += d.aAuxAL;
  g_depop[kAR] += d.aAuxAR;
  g_depop[kAS] += d.aAuxAS;
  g_depop[kBL] += d.aAuxBL;
  g_depop[kBR] += d.aAuxBR;
  g_depop[kBS] += d.aAuxBS;
  std::memset(&v->pb.dpop, 0, sizeof v->pb.dpop);
}

void set_pb_default(AXVPB* v) {
  v->pb.state = AX_PB_STATE_STOP;
  v->pb.itd.flag = AX_PB_ITD_OFF;
  v->sync = AX_SYNC_USER_STATE | AX_SYNC_USER_ITD | AX_SYNC_USER_UPDATE;
  v->updateMS = v->updateCounter = v->updateTotal = 0;
  v->updateWrite = v->updateData;
  v->depop = 0;
}

void init_poly_tables() {
  const float cutoff[3] = {0.5f, 0.75f, 1.0f};  // 8, 12, 16 kHz relative to the 16 kHz Nyquist
  for (int c = 0; c < 3; c++)
    for (int p = 0; p < 128; p++) {
      const float frac = p / 128.0f;
      float w[4], sum = 0;
      for (int k = 0; k < 4; k++) {
        const float x = (k - 1) - frac;  // taps at -1, 0, 1, 2 around the interpolation point
        const float t = 3.14159265f * cutoff[c] * x;
        const float sinc = std::fabs(x) < 1e-6f ? 1.0f : std::sin(t) / t;
        const float win = 0.5f + 0.5f * std::cos(3.14159265f * x / 2.0f);  // Hann over +-2
        w[k] = sinc * win;
        sum += w[k];
      }
      for (int k = 0; k < 4; k++) g_poly[c][p][k] = w[k] / sum;
    }
}

// ---- sample fetch -----------------------------------------------------------------------------

inline u32 get32(u16 hi, u16 lo) { return (static_cast<u32>(hi) << 16) | lo; }
inline void put32(u16& hi, u16& lo, u32 v) {
  hi = static_cast<u16>(v >> 16);
  lo = static_cast<u16>(v);
}

// Reads the next sample of a running voice and advances its address (end of data, loops).
int16_t fetch(AXPB& pb, const uint8_t* aram) {
  if (pb.state != AX_PB_STATE_RUN) return 0;
  u32 cur = get32(pb.addr.currentAddressHi, pb.addr.currentAddressLo) & 0x3FFFFFFFu;
  const u32 end = get32(pb.addr.endAddressHi, pb.addr.endAddressLo) & 0x3FFFFFFFu;
  int16_t out;
  int16_t yn1 = static_cast<int16_t>(pb.adpcm.yn1), yn2 = static_cast<int16_t>(pb.adpcm.yn2);
  const s32 gain = static_cast<s16>(pb.adpcm.gain);
  switch (pb.addr.format) {
    case AX_PB_FORMAT_PCM16: {
      const u32 a = (cur * 2) & 0xFFFFFEu;
      const s32 s = static_cast<s16>((aram[a] << 8) | aram[a + 1]);
      out = clamp16((gain * s) >> 11);
      break;
    }
    case AX_PB_FORMAT_PCM8: {
      const s32 s = static_cast<s8>(aram[cur & 0xFFFFFFu]);
      out = clamp16(gain * s);
      break;
    }
    default: {  // DSP-ADPCM
      if ((cur & 15) < 2) {  // at a frame header: load predictor/scale, skip to the first sample
        pb.adpcm.pred_scale = aram[((cur & ~15u) >> 1) & 0xFFFFFFu];
        cur = (cur & ~15u) + 2;
      }
      const u8 b = aram[(cur >> 1) & 0xFFFFFFu];
      out = fzgx::port::audio::dsp_adpcm_sample((cur & 1) ? (b & 0xF) : (b >> 4), pb.adpcm.pred_scale,
                                                reinterpret_cast<const int16_t*>(pb.adpcm.a), yn1, yn2);
      break;
    }
  }
  if (pb.addr.format != AX_PB_FORMAT_ADPCM) {
    yn2 = yn1;
    yn1 = out;
  }
  if (cur == end) {
    if (pb.addr.loopFlag) {
      cur = get32(pb.addr.loopAddressHi, pb.addr.loopAddressLo) & 0x3FFFFFFFu;
      if (pb.addr.format == AX_PB_FORMAT_ADPCM) {
        pb.adpcm.pred_scale = pb.adpcmLoop.loop_pred_scale;
        if (pb.type != AX_PB_TYPE_STREAM) {
          yn1 = static_cast<int16_t>(pb.adpcmLoop.loop_yn1);
          yn2 = static_cast<int16_t>(pb.adpcmLoop.loop_yn2);
        }
      }
    } else {
      pb.state = AX_PB_STATE_STOP;
    }
  } else {
    cur++;
  }
  pb.adpcm.yn1 = static_cast<u16>(yn1);
  pb.adpcm.yn2 = static_cast<u16>(yn2);
  put32(pb.addr.currentAddressHi, pb.addr.currentAddressLo, cur);
  return out;
}

// Produces `n` samples at the output rate through the voice's sample-rate converter.
void render_source(AXPB& pb, int16_t* out, int n, const uint8_t* aram) {
  int16_t h[4];
  for (int i = 0; i < 4; i++) h[i] = static_cast<int16_t>(pb.src.last_samples[i]);
  if (pb.srcSelect == AX_PB_SRCSEL_NONE) {
    for (int i = 0; i < n; i++) {
      h[0] = h[1];
      h[1] = h[2];
      h[2] = h[3];
      h[3] = fetch(pb, aram);
      out[i] = h[3];
    }
  } else {
    const u32 ratio = get32(pb.src.ratioHi, pb.src.ratioLo);
    u32 frac = pb.src.currentAddressFrac;
    const bool linear = pb.srcSelect == AX_PB_SRCSEL_LINEAR;
    const float(*poly)[4] = g_poly[pb.coefSelect < 3 ? pb.coefSelect : 2];
    for (int i = 0; i < n; i++) {
      if (linear) {
        out[i] = static_cast<int16_t>(h[1] + ((static_cast<s32>(h[2] - h[1]) * static_cast<s32>(frac)) >> 16));
      } else {
        const float* w = poly[frac >> 9];
        out[i] = clamp16(static_cast<s32>(std::lrintf(w[0] * h[0] + w[1] * h[1] + w[2] * h[2] + w[3] * h[3])));
      }
      frac += ratio;
      while (frac >= 0x10000u) {
        h[0] = h[1];
        h[1] = h[2];
        h[2] = h[3];
        h[3] = fetch(pb, aram);
        frac -= 0x10000u;
      }
    }
    pb.src.currentAddressFrac = static_cast<u16>(frac);
  }
  for (int i = 0; i < 4; i++) pb.src.last_samples[i] = static_cast<u16>(h[i]);
}

// Adds `in` scaled by a (possibly ramping) volume to a bus; returns the last contribution (de-pop).
// Each contribution is clamped to 16 bits and the 16-bit volume register wraps, like the DSP.
s16 mix_into(int32_t* bus, const int16_t* in, u16& vol, u16 delta, bool ramp) {
  u16 v = vol;
  const u16 d = ramp ? delta : 0;
  s16 last = 0;
  for (int i = 0; i < kAxFrame; i++) {
    last = clamp16((static_cast<s32>(in[i]) * v) >> 15);
    bus[i] += last;
    v = static_cast<u16>(v + d);
  }
  vol = v;
  return last;
}

void render_voice(AXVPB* v, const uint8_t* aram) {
  AXPB& pb = v->pb;
  if (pb.state != AX_PB_STATE_RUN) return;
  int16_t buf[32 + kAxFrame];
  int16_t* s = buf + 32;
  render_source(pb, s, kAxFrame, aram);

  // volume envelope (a signed 1.15 volume on the GameCube; the 16-bit register wraps)
  u16 vol = pb.ve.currentVolume;
  const u16 dv = pb.ve.currentDelta;
  for (int i = 0; i < kAxFrame; i++) {
    s[i] = clamp16((static_cast<s32>(s[i]) * static_cast<s16>(vol)) >> 15);
    vol = static_cast<u16>(vol + dv);
  }
  pb.ve.currentVolume = vol;
  if (trace_on()) {
    VoiceExtra& t = g_extra[v->index];
    t.trace_frames++;
    for (int i = 0; i < kAxFrame; i++) t.trace_peak = std::max(t.trace_peak, std::abs(static_cast<s32>(s[i])));
  }

  // one-pole low-pass
  if (pb.lpf.on) {
    s32 y = static_cast<s16>(pb.lpf.yn1);
    const s32 a0 = pb.lpf.a0, b0 = static_cast<s16>(pb.lpf.b0);
    for (int i = 0; i < kAxFrame; i++) {
      y = clamp16((a0 * s[i] + b0 * y) >> 15);
      s[i] = static_cast<int16_t>(y);
    }
    pb.lpf.yn1 = static_cast<u16>(y);
  }

  // interaural time difference: the left/right buses read the signal delayed by up to 31 samples
  const int16_t* left = s;
  const int16_t* right = s;
  int16_t ld[kAxFrame], rd[kAxFrame];
  VoiceExtra& x = g_extra[v->index];
  if (pb.itd.flag == AX_PB_ITD_ON) {
    pb.itd.shiftL = pb.itd.targetShiftL > 31 ? 31 : pb.itd.targetShiftL;
    pb.itd.shiftR = pb.itd.targetShiftR > 31 ? 31 : pb.itd.targetShiftR;
    std::memcpy(buf, x.itd_hist, sizeof x.itd_hist);
    for (int i = 0; i < kAxFrame; i++) {
      ld[i] = s[i - pb.itd.shiftL];
      rd[i] = s[i - pb.itd.shiftR];
    }
    left = ld;
    right = rd;
  }
  std::memcpy(x.itd_hist, s + kAxFrame - 32, sizeof x.itd_hist);

  const u16 c = pb.mixerCtrl;
  AXPBMIX& m = pb.mix;
  AXPBDPOP& d = pb.dpop;
  d = AXPBDPOP{};
  if (c & AX_PB_MIXCTRL_L) d.aL = mix_into(g_bus[kL], left, m.vL, m.vDeltaL, c & AX_PB_MIXCTRL_RAMP);
  if (c & AX_PB_MIXCTRL_R) d.aR = mix_into(g_bus[kR], right, m.vR, m.vDeltaR, c & AX_PB_MIXCTRL_RAMP);
  if (c & AX_PB_MIXCTRL_S) d.aS = mix_into(g_bus[kS], s, m.vS, m.vDeltaS, c & AX_PB_MIXCTRL_RAMP);
  if (c & AX_PB_MIXCTRL_A_L)
    d.aAuxAL = mix_into(g_bus[kAL], left, m.vAuxAL, m.vDeltaAuxAL, c & AX_PB_MIXCTRL_A_LR_RAMP);
  if (c & AX_PB_MIXCTRL_A_R)
    d.aAuxAR = mix_into(g_bus[kAR], right, m.vAuxAR, m.vDeltaAuxAR, c & AX_PB_MIXCTRL_A_LR_RAMP);
  if (c & AX_PB_MIXCTRL_A_S)
    d.aAuxAS = mix_into(g_bus[kAS], s, m.vAuxAS, m.vDeltaAuxAS, c & AX_PB_MIXCTRL_A_S_RAMP);
  if (c & AX_PB_MIXCTRL_B_L)
    d.aAuxBL = mix_into(g_bus[kBL], left, m.vAuxBL, m.vDeltaAuxBL, c & AX_PB_MIXCTRL_B_LR_RAMP);
  if (c & AX_PB_MIXCTRL_B_R)
    d.aAuxBR = mix_into(g_bus[kBR], right, m.vAuxBR, m.vDeltaAuxBR, c & AX_PB_MIXCTRL_B_LR_RAMP);
  if (c & AX_PB_MIXCTRL_B_S)
    d.aAuxBS = mix_into(g_bus[kBS], s, m.vAuxBS, m.vDeltaAuxBS, c & AX_PB_MIXCTRL_B_S_RAMP);
  if (pb.state != AX_PB_STATE_RUN) d = AXPBDPOP{};  // ran out of data: it ended on its own
}

// The start of every bus: a ramp from its de-pop accumulator towards 0, at most 20 per sample
// (step = accumulator / 160, rounded towards 0; a step of 0 drops the accumulator).
void init_buses() {
  for (int b = 0; b < kBusCount; b++) {
    s32& acc = g_depop[b];
    s32 step = acc / 160;
    if (step == 0) {
      acc = 0;
      std::memset(g_bus[b], 0, sizeof g_bus[b]);
      continue;
    }
    step = step > 20 ? 20 : step < -20 ? -20 : step;
    const s32 value = acc;
    acc -= step * 160;
    for (int i = 0; i < kAxFrame; i++) g_bus[b][i] = value - i * step;
  }
}

void init_compressor_table() {
  for (int r = 0; r < kCompAttack + kCompRelease; r++) {
    double from, to;
    if (r < kCompAttack) {
      from = -0.4 * r;
      to = -4.0;
    } else {
      const int p = r - kCompAttack;
      from = -0.4 * (p + 1);
      to = -0.4 * p;
    }
    for (int i = 0; i < kAxFrame; i++) {
      const double db = from + (to - from) * (i + 1) / kAxFrame;
      g_comp_table[r][i] = static_cast<u16>(std::pow(10.0, db / 20.0) * 32768.0);
    }
  }
}

// The DSP's compressor on main L/R: a frame with a sample above the threshold gets the attack ramp
// that starts at the current release level, then 10 frames of release ramps.
void run_compressor() {
  bool triggered = false;
  for (int i = 0; i < kAxFrame && !triggered; i++)
    triggered = std::abs(g_bus[kL][i]) > kCompThreshold || std::abs(g_bus[kR][i]) > kCompThreshold;
  const u16* ramp;
  if (triggered) {
    ramp = g_comp_table[g_comp_pos];
    g_comp_pos = kCompRelease;
  } else if (g_comp_pos) {
    ramp = g_comp_table[kCompAttack + --g_comp_pos];
  } else {
    return;
  }
  for (int i = 0; i < kAxFrame; i++) {
    g_bus[kL][i] = static_cast<int32_t>((static_cast<int64_t>(g_bus[kL][i]) * ramp[i]) >> 15);
    g_bus[kR][i] = static_cast<int32_t>((static_cast<int64_t>(g_bus[kR][i]) * ramp[i]) >> 15);
  }
}

AXPROFILE* profile_slot() {
  if (!g_profile || !g_profile_max) return nullptr;
  AXPROFILE* p = &g_profile[g_profile_pos];
  g_profile_pos = (g_profile_pos + 1) % g_profile_max;
  if (g_profile_count < g_profile_max) g_profile_count++;
  return p;
}

std::vector<fzgx::port::audio::FrameMixer>& frame_mixers() {
  static std::vector<fzgx::port::audio::FrameMixer> v;
  return v;
}

}  // namespace

namespace fzgx::port::audio {

Usage usage() {
  Usage u;
  for (const AXVPB& v : g_vpb) {
    if (v.priority != AX_PRIORITY_FREE) u.voices_acquired++;
    if (v.pb.state == AX_PB_STATE_RUN) u.voices_running++;
  }
  detail::aram_usage(u.aram_bytes, u.aram_blocks);
  return u;
}

void add_frame_mixer(FrameMixer fn) {
  for (FrameMixer f : frame_mixers())
    if (f == fn) return;
  frame_mixers().push_back(fn);
}

namespace detail {

bool ax_initialized() { return g_init; }

uint16_t compressor_gain(int ramp, int sample) { return g_comp_table[ramp][sample]; }

void ax_frame(int16_t* out) {
  AXPROFILE* prof = profile_slot();
  if (prof) prof->axFrameStart = OSGetTime();
  if (prof) prof->userCallbackStart = OSGetTime();
  if (g_user_callback) g_user_callback();
  if (prof) prof->userCallbackEnd = OSGetTime();

  init_buses();
  if (g_mode != AX_MODE_DPL2) {  // the previous frame's surround bus starts main L/R
    for (int i = 0; i < kAxFrame; i++) {
      g_bus[kL][i] = g_mode == AX_MODE_SURROUND ? -g_prev_s[i] : g_prev_s[i];
      g_bus[kR][i] = g_prev_s[i];
      g_bus[kS][i] = 0;
    }
  }
  const uint8_t* ar = aram();
  u32 voices = 0;
  for (AXVPB& v : g_vpb) {
    VoiceExtra& t = g_extra[v.index];
    if (t.traced && (v.pb.state != AX_PB_STATE_RUN || (v.sync & AX_SYNC_USER_STATE))) {
      trace("voice %2u end after %u frames, peak %d\n", v.index, t.trace_frames, t.trace_peak);
      t.traced = false;
    }
    if (v.pb.state != AX_PB_STATE_RUN) continue;
    voices++;
    if ((v.sync & AX_SYNC_USER_STATE) && trace_on()) {
      const AXPB& pb = v.pb;
      t.traced = true;
      t.trace_frames = 0;
      t.trace_peak = 0;
      trace("voice %2u start fmt %u src %u/%u ratio %.4f cur %08X loop %08X end %08X lp %u ve %04X%+d mix %04X "
            "L %04X R %04X S %04X A %04X/%04X B %04X/%04X itd %u lpf %u\n",
            v.index, pb.addr.format, pb.srcSelect, pb.coefSelect, get32(pb.src.ratioHi, pb.src.ratioLo) / 65536.0,
            get32(pb.addr.currentAddressHi, pb.addr.currentAddressLo),
            get32(pb.addr.loopAddressHi, pb.addr.loopAddressLo), get32(pb.addr.endAddressHi, pb.addr.endAddressLo),
            pb.addr.loopFlag, pb.ve.currentVolume, static_cast<s16>(pb.ve.currentDelta), pb.mixerCtrl, pb.mix.vL,
            pb.mix.vR, pb.mix.vS, pb.mix.vAuxAL, pb.mix.vAuxAR, pb.mix.vAuxBL, pb.mix.vAuxBR, pb.itd.flag, pb.lpf.on);
    }
    render_voice(&v, ar);
    v.sync = 0;
  }
  for (FrameMixer f : frame_mixers()) f(g_bus[kL], g_bus[kR], kAxFrame);

  if (prof) prof->auxProcessingStart = OSGetTime();
  const bool dpl2 = g_mode == AX_MODE_DPL2;
  const u32 now_slot = g_aux_slot, back_slot = (g_aux_slot + 1) % 3;  // back: written two frames ago
  bool aux_on[2];
  for (int a = 0; a < 2; a++) {
    int32_t (*slot)[kAxFrame] = g_aux_ret[a][now_slot];
    aux_on[a] = g_aux_cb[a] != nullptr && !(a == 1 && dpl2);  // DPL2: aux B carries the rear channels
    if (aux_on[a]) {
      const int base = a == 0 ? kAL : kBL;
      for (int c = 0; c < 3; c++) std::memcpy(slot[c], g_bus[base + c], sizeof slot[c]);
      int32_t* bufs[3] = {slot[0], slot[1], slot[2]};
      g_aux_cb[a](bufs, g_aux_ctx[a]);
    } else {
      std::memset(slot, 0, sizeof g_aux_ret[a][now_slot]);
    }
  }
  g_aux_slot = back_slot;
  if (prof) prof->auxProcessingEnd = OSGetTime();

  for (int a = 0; a < 2; a++) {
    if (!aux_on[a]) continue;
    for (int c = 0; c < 3; c++)
      for (int i = 0; i < kAxFrame; i++) g_bus[kL + c][i] += g_aux_ret[a][back_slot][c][i];
  }
  if (!dpl2) {
    run_compressor();
    std::memcpy(g_prev_s, g_bus[kS], sizeof g_prev_s);
    for (int i = 0; i < kAxFrame; i++) {
      out[2 * i] = clamp16(g_bus[kL][i]);
      out[2 * i + 1] = clamp16(g_bus[kR][i]);
    }
  } else {  // port: approximation (matrix surround of main S, aux B L/R as the rear channels)
    for (int i = 0; i < kAxFrame; i++) {
      s32 l = g_bus[kL][i] - g_bus[kS][i];
      s32 r = g_bus[kR][i] + g_bus[kS][i];
      const float rl = static_cast<float>(g_bus[kBL][i]), rr = static_cast<float>(g_bus[kBR][i]);
      l -= static_cast<s32>(0.8165f * rl + 0.5774f * rr);
      r += static_cast<s32>(0.5774f * rl + 0.8165f * rr);
      out[2 * i] = clamp16(l);
      out[2 * i + 1] = clamp16(r);
    }
  }
  if (prof) {
    prof->axFrameEnd = OSGetTime();
    prof->axNumVoices = voices;
  }
}

}  // namespace detail
}  // namespace fzgx::port::audio

extern "C" {

void AXInit(void) {
  if (g_init) return;
  OSReport("<< Dolphin SDK - AX\tnative >>\n");
  std::memset(g_vpb, 0, sizeof g_vpb);
  std::memset(g_head, 0, sizeof g_head);
  std::memset(g_tail, 0, sizeof g_tail);
  std::memset(g_depop, 0, sizeof g_depop);
  std::memset(g_prev_s, 0, sizeof g_prev_s);
  std::memset(g_aux_ret, 0, sizeof g_aux_ret);
  g_aux_slot = 0;
  g_comp_pos = 0;
  init_compressor_table();
  std::memset(g_extra, 0, sizeof g_extra);
  init_poly_tables();
  for (int i = AX_MAX_VOICES - 1; i >= 0; i--) {
    AXVPB* v = &g_vpb[i];
    v->index = static_cast<u32>(i);
    set_pb_default(v);
    stack_push(AX_PRIORITY_FREE, v);
  }
  g_user_callback = nullptr;
  g_aux_cb[0] = g_aux_cb[1] = nullptr;
  g_aux_ctx[0] = g_aux_ctx[1] = nullptr;
  g_mode = AX_MODE_STEREO;
  g_profile = nullptr;
  g_init = true;
  fzgx::port::audio::init(fzgx::port::options().headless);  // no-op if the app opened audio already
}

void AXQuit(void) {
  const BOOL level = OSDisableInterrupts();
  g_init = false;
  g_user_callback = nullptr;
  g_aux_cb[0] = g_aux_cb[1] = nullptr;
  for (AXVPB& v : g_vpb) v.pb.state = AX_PB_STATE_STOP;
  OSRestoreInterrupts(level);
}

AXVPB* AXAcquireVoice(u32 priority, AXVoiceCallback callback, u32 userContext) {
  if (priority >= AX_PRIORITY_STACKS) priority = AX_PRIORITY_STACKS - 1;
  const BOOL level = OSDisableInterrupts();
  AXVPB* v = g_head[AX_PRIORITY_FREE];
  if (v) {
    stack_remove(v);
  } else {
    // steal the oldest voice of the lowest priority below the request
    for (u32 p = AX_PRIORITY_LOWEST; p < priority && !v; p++) {
      if (!g_tail[p]) continue;
      v = g_tail[p];
      stack_remove(v);
      if (v->pb.state == AX_PB_STATE_RUN) {
        v->depop = 1;
        depop_voice(v);
      }
      if (v->callback) v->callback(v);
    }
  }
  if (v) {
    stack_push(priority, v);
    v->callback = callback;
    v->userContext = userContext;
    set_pb_default(v);
  }
  OSRestoreInterrupts(level);
  return v;
}

void AXFreeVoice(AXVPB* v) {
  if (!v) return;
  const BOOL level = OSDisableInterrupts();
  stack_remove(v);
  if (v->pb.state == AX_PB_STATE_RUN) depop_voice(v);
  set_pb_default(v);
  v->callback = nullptr;
  stack_push(AX_PRIORITY_FREE, v);
  OSRestoreInterrupts(level);
}

void AXSetVoicePriority(AXVPB* v, u32 priority) {
  if (priority >= AX_PRIORITY_STACKS) priority = AX_PRIORITY_STACKS - 1;
  const BOOL level = OSDisableInterrupts();
  stack_remove(v);
  stack_push(priority, v);
  OSRestoreInterrupts(level);
}

void AXRegisterCallback(AXUserCallback callback) { g_user_callback = callback; }

void AXRegisterAuxACallback(AXAuxCallback callback, void* context) {
  if (callback != g_aux_cb[0] || context != g_aux_ctx[0]) trace("aux A callback %p\n", context);
  g_aux_cb[0] = callback;
  g_aux_ctx[0] = context;
}
void AXRegisterAuxBCallback(AXAuxCallback callback, void* context) {
  if (callback != g_aux_cb[1] || context != g_aux_ctx[1]) trace("aux B callback %p\n", context);
  g_aux_cb[1] = callback;
  g_aux_ctx[1] = context;
}
void AXGetAuxACallback(AXAuxCallback* callback, void** context) {
  *callback = g_aux_cb[0];
  *context = g_aux_ctx[0];
}
void AXGetAuxBCallback(AXAuxCallback* callback, void** context) {
  *callback = g_aux_cb[1];
  *context = g_aux_ctx[1];
}

void AXSetMode(u32 mode) { g_mode = mode; }
u32 AXGetMode(void) { return g_mode; }

void AXSetVoiceSrcType(AXVPB* v, u32 type) {
  AXPB& pb = v->pb;
  switch (type) {
    case AX_SRC_TYPE_NONE: pb.srcSelect = AX_PB_SRCSEL_NONE; break;
    case AX_SRC_TYPE_LINEAR: pb.srcSelect = AX_PB_SRCSEL_LINEAR; break;
    case AX_SRC_TYPE_4TAP_8K:
      pb.srcSelect = AX_PB_SRCSEL_POLYPHASE;
      pb.coefSelect = AX_PB_COEFSEL_8KHZ;
      break;
    case AX_SRC_TYPE_4TAP_12K:
      pb.srcSelect = AX_PB_SRCSEL_POLYPHASE;
      pb.coefSelect = AX_PB_COEFSEL_12KHZ;
      break;
    case AX_SRC_TYPE_4TAP_16K:
      pb.srcSelect = AX_PB_SRCSEL_POLYPHASE;
      pb.coefSelect = AX_PB_COEFSEL_16KHZ;
      break;
    default: break;
  }
  v->sync |= AX_SYNC_USER_SRCSELECT;
}

void AXSetVoiceState(AXVPB* v, u16 state) {
  if (v->pb.state == state) return;
  v->pb.state = state;
  v->sync |= AX_SYNC_USER_STATE;
  if (state == AX_PB_STATE_STOP) {
    v->depop = 1;
    depop_voice(v);
  }
}

void AXSetVoiceType(AXVPB* v, u16 type) {
  v->pb.type = type;
  v->sync |= AX_SYNC_USER_TYPE;
}

void AXSetVoiceMix(AXVPB* v, const AXPBMIX* mix) {
  v->pb.mix = *mix;
  u16 c = 0;
  if (mix->vL) c |= AX_PB_MIXCTRL_L;
  if (mix->vR) c |= AX_PB_MIXCTRL_R;
  if (mix->vS) c |= AX_PB_MIXCTRL_S;
  if (mix->vDeltaL || mix->vDeltaR || mix->vDeltaS)
    c |= AX_PB_MIXCTRL_L | AX_PB_MIXCTRL_R | AX_PB_MIXCTRL_S | AX_PB_MIXCTRL_RAMP;
  if (mix->vAuxAL) c |= AX_PB_MIXCTRL_A_L;
  if (mix->vAuxAR) c |= AX_PB_MIXCTRL_A_R;
  if (mix->vDeltaAuxAL || mix->vDeltaAuxAR) c |= AX_PB_MIXCTRL_A_L | AX_PB_MIXCTRL_A_R | AX_PB_MIXCTRL_A_LR_RAMP;
  if (mix->vAuxAS) c |= AX_PB_MIXCTRL_A_S;
  if (mix->vDeltaAuxAS) c |= AX_PB_MIXCTRL_A_S | AX_PB_MIXCTRL_A_S_RAMP;
  if (mix->vAuxBL) c |= AX_PB_MIXCTRL_B_L;
  if (mix->vAuxBR) c |= AX_PB_MIXCTRL_B_R;
  if (mix->vDeltaAuxBL || mix->vDeltaAuxBR) c |= AX_PB_MIXCTRL_B_L | AX_PB_MIXCTRL_B_R | AX_PB_MIXCTRL_B_LR_RAMP;
  if (mix->vAuxBS) c |= AX_PB_MIXCTRL_B_S;
  if (mix->vDeltaAuxBS) c |= AX_PB_MIXCTRL_B_S | AX_PB_MIXCTRL_B_S_RAMP;
  v->pb.mixerCtrl = c;
  v->sync |= AX_SYNC_USER_MIX | AX_SYNC_USER_MIXCTRL;
}

void AXSetVoiceItdOn(AXVPB* v) {
  AXPBITD& itd = v->pb.itd;
  itd.flag = AX_PB_ITD_ON;
  itd.shiftL = itd.shiftR = itd.targetShiftL = itd.targetShiftR = 0;
  std::memset(g_extra[v->index].itd_hist, 0, sizeof g_extra[v->index].itd_hist);
  v->sync = (v->sync & ~AX_SYNC_USER_ITDTARGET) | AX_SYNC_USER_ITD;
}

void AXSetVoiceItdTarget(AXVPB* v, u16 lShift, u16 rShift) {
  v->pb.itd.targetShiftL = lShift;
  v->pb.itd.targetShiftR = rShift;
  v->sync |= AX_SYNC_USER_ITDTARGET;
}

void AXSetVoiceDpop(AXVPB* v, const AXPBDPOP* dpop) {
  v->pb.dpop = *dpop;
  v->sync |= AX_SYNC_USER_DPOP;
}

void AXSetVoiceVe(AXVPB* v, const AXPBVE* ve) {
  v->pb.ve = *ve;
  v->sync |= AX_SYNC_USER_VE;
}

void AXSetVoiceVeDelta(AXVPB* v, s16 delta) {
  v->pb.ve.currentDelta = delta;
  v->sync |= AX_SYNC_USER_VEDELTA;
}

void AXSetVoiceAddr(AXVPB* v, const AXPBADDR* addr) {
  AXPB& pb = v->pb;
  pb.addr = *addr;
  switch (addr->format) {
    case AX_PB_FORMAT_PCM16:
    case AX_PB_FORMAT_PCM8:
      std::memset(pb.adpcm.a, 0, sizeof pb.adpcm.a);
      pb.adpcm.gain = addr->format == AX_PB_FORMAT_PCM16 ? 0x0800 : 0x0100;
      pb.adpcm.pred_scale = 0;
      pb.adpcm.yn1 = pb.adpcm.yn2 = 0;
      break;
    default: break;
  }
  v->sync &= ~(AX_SYNC_USER_LOOP | AX_SYNC_USER_LOOPADDR | AX_SYNC_USER_ENDADDR | AX_SYNC_USER_CURRADDR);
  v->sync |= AX_SYNC_USER_ADDR | AX_SYNC_USER_ADPCM;
}

void AXSetVoiceLoop(AXVPB* v, u16 loop) {
  v->pb.addr.loopFlag = loop;
  v->sync |= AX_SYNC_USER_LOOP;
}

void AXSetVoiceLoopAddr(AXVPB* v, u32 address) {
  put32(v->pb.addr.loopAddressHi, v->pb.addr.loopAddressLo, address);
  v->sync |= AX_SYNC_USER_LOOPADDR;
}

void AXSetVoiceEndAddr(AXVPB* v, u32 address) {
  put32(v->pb.addr.endAddressHi, v->pb.addr.endAddressLo, address);
  v->sync |= AX_SYNC_USER_ENDADDR;
}

void AXSetVoiceCurrentAddr(AXVPB* v, u32 address) {
  put32(v->pb.addr.currentAddressHi, v->pb.addr.currentAddressLo, address);
  v->sync |= AX_SYNC_USER_CURRADDR;
}

void AXSetVoiceAdpcm(AXVPB* v, const AXPBADPCM* adpcm) {
  v->pb.adpcm = *adpcm;
  v->sync |= AX_SYNC_USER_ADPCM;
}

void AXSetVoiceSrc(AXVPB* v, const AXPBSRC* src) {
  v->pb.src = *src;
  v->sync = (v->sync & ~AX_SYNC_USER_SRCRATIO) | AX_SYNC_USER_SRC;
}

void AXSetVoiceSrcRatio(AXVPB* v, f32 ratio) {
  u32 r = static_cast<u32>(ratio * 65536.0f);
  if (ratio <= 0.0f) r = 0;
  if (r > 0x40000u) r = 0x40000u;
  put32(v->pb.src.ratioHi, v->pb.src.ratioLo, r);
  v->sync |= AX_SYNC_USER_SRCRATIO;
}

void AXSetVoiceAdpcmLoop(AXVPB* v, const AXPBADPCMLOOP* adpcmloop) {
  v->pb.adpcmLoop = *adpcmloop;
  v->sync |= AX_SYNC_USER_ADPCMLOOP;
}

void AXSetVoiceLpf(AXVPB* v, const AXPBLPF* lpf) {
  v->pb.lpf = *lpf;
  v->sync |= AX_SYNC_USER_LPF;
}

void AXSetVoiceLpfCoefs(AXVPB* v, u16 a0, u16 b0) {
  v->pb.lpf.a0 = a0;
  v->pb.lpf.b0 = b0;
  v->sync |= AX_SYNC_USER_LPF_COEF;
}

void AXInitProfile(AXPROFILE* profile, u32 maxProfiles) {
  g_profile = profile;
  g_profile_max = maxProfiles;
  g_profile_pos = g_profile_count = 0;
}

u32 AXGetProfile(void) {
  const u32 n = g_profile_count;
  g_profile_count = 0;
  return n;
}

void AXUnknownClearFlags(void) {}

}  // extern "C"
