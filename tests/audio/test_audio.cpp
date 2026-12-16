// Audio unit tests: DSP-ADPCM, the AX mixer (PCM16 / ADPCM voices, loops, ramps, aux return latency,
// compressor), MIX levels, AXART cents, AR allocation, the AXFX effects (console signal paths), the ADX
// decoder (round trip through a small test encoder) and the AHX filter bank (analysis + synthesis
// reconstruction). With FZGX_DATA: ADXT streaming and a sasnd bank wave played through an AX voice. "test_audio
// device-switch" (ctest audio_device_switch): a sound card chosen by its name follows the devices that come and go, on
// SDL's silent dummy driver.
#include <SDL3/SDL.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "audio/audio_port.h"
#include "audio/dsp_adpcm.h"
#include "cri/cri_adxt.h"
#include "cri/cri_codec.h"
#include "dolphin/ar.h"
#include "dolphin/ax.h"
#include "dolphin/axart.h"
#include "dolphin/axfx.h"
#include "dolphin/dvd.h"
#include "dolphin/mix.h"
#include "extract.h"
#include "gcax_bank.h"
#include "port.h"

static int failures = 0;
#define CHECK(cond)                                                                    \
  do {                                                                                 \
    if (!(cond)) {                                                                     \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);    \
      failures++;                                                                      \
    }                                                                                  \
  } while (0)

using namespace fzgx::port;

static void test_dsp_adpcm() {
  // predictor 0 with zero coefficients, scale exponent 0: samples are the signed nibbles << 0
  const uint8_t frame[8] = {0x00, 0x12, 0x7F, 0x8E, 0x00, 0x00, 0x00, 0x00};
  int16_t coefs[16] = {};
  int16_t out[14];
  audio::dsp_adpcm_decode(frame, 14, coefs, out);
  CHECK(out[0] == 1 && out[1] == 2 && out[2] == 7 && out[3] == -1 && out[4] == -8 && out[5] == -2);
  // coefficient 1.0 on the previous sample (2048 in 4.11), scale exponent 2: running sum of 4s
  const uint8_t frame2[8] = {0x12, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11};
  coefs[2] = 2048;  // predictor 1, first coefficient
  audio::dsp_adpcm_decode(frame2, 14, coefs, out);
  for (int i = 0; i < 14; i++) CHECK(out[i] == 4 * (i + 1));
  CHECK(audio::dsp_adpcm_nibble_address(0x100, 0) == 0x102);
  CHECK(audio::dsp_adpcm_nibble_address(0x100, 14) == 0x112);
}

static void test_ar() {
  static u32 stack[8];
  ARInit(stack, 8);
  const u32 a = ARAlloc(0x1000), b = ARAlloc(0x2000);
  CHECK(a == AR_ARAM_RESERVED && b == a + 0x1000);
  u32 len = 0;
  ARFree(&len);
  CHECK(len == 0x2000);
  CHECK(ARAlloc(0x10) == b);
}

// A sample after the voice's volume envelope at its "unity" 0x7FFF (signed 1.15 on the GameCube).
static int16_t ve_unity(int16_t s) { return static_cast<int16_t>((s * 0x7FFF) >> 15); }

// Runs silent AX frames until the de-pop ramps of voices stopped by earlier tests have died out.
static void drain_depop() {
  int16_t out[audio::kAxFrame * 2];
  for (int f = 0; f < 1000; f++) audio::detail::ax_frame(out);
}

static AXVPB* start_voice(u32 aram_addr_bytes, u32 samples, u16 format, bool loop) {
  AXVPB* v = AXAcquireVoice(15, nullptr, 0);
  CHECK(v != nullptr);
  if (!v) return nullptr;
  AXPBADDR addr{};
  addr.loopFlag = loop ? AXPBADDR_LOOP_ON : AXPBADDR_LOOP_OFF;
  addr.format = format;
  u32 start = 0, end = 0;
  if (format == AX_PB_FORMAT_PCM16) {
    start = aram_addr_bytes / 2;
    end = start + samples - 1;
  } else {  // ADPCM: nibble addresses
    start = aram_addr_bytes * 2 + 2;
    end = audio::dsp_adpcm_nibble_address(aram_addr_bytes * 2, samples - 1);
  }
  addr.loopAddressHi = static_cast<u16>(start >> 16);
  addr.loopAddressLo = static_cast<u16>(start);
  addr.endAddressHi = static_cast<u16>(end >> 16);
  addr.endAddressLo = static_cast<u16>(end);
  addr.currentAddressHi = static_cast<u16>(start >> 16);
  addr.currentAddressLo = static_cast<u16>(start);
  AXSetVoiceAddr(v, &addr);
  AXSetVoiceSrcType(v, AX_SRC_TYPE_NONE);
  AXPBMIX mix{};
  mix.vL = mix.vR = 0x8000;
  AXSetVoiceMix(v, &mix);
  AXPBVE ve{0x7FFF, 0};
  AXSetVoiceVe(v, &ve);
  return v;
}

static void test_ax_voices() {
  // PCM16 voice at 1:1: the output equals the samples (stereo, unity volumes, no surround).
  std::vector<uint8_t> pcm(2 * 400);
  for (int i = 0; i < 400; i++) {
    const int16_t s = static_cast<int16_t>(std::lrint(8000.0 * std::sin(i * 0.05)));
    pcm[2 * i] = static_cast<uint8_t>(s >> 8);
    pcm[2 * i + 1] = static_cast<uint8_t>(s);
  }
  const u32 at = 0x10000;
  ARStartDMA(ARAM_DIR_MRAM_TO_ARAM, reinterpret_cast<uintptr_t>(pcm.data()), at, static_cast<u32>(pcm.size()));
  AXVPB* v = start_voice(at, 400, AX_PB_FORMAT_PCM16, false);
  AXSetVoiceState(v, AX_PB_STATE_RUN);
  int16_t out[audio::kAxFrame * 2];
  int mismatches = 0;
  for (int f = 0; f < 3; f++) {
    audio::detail::ax_frame(out);
    for (int i = 0; i < audio::kAxFrame; i++) {
      const int n = f * audio::kAxFrame + i;
      const int16_t want = n < 400 ? ve_unity(static_cast<int16_t>((pcm[2 * n] << 8) | pcm[2 * n + 1])) : 0;
      if (out[2 * i] != want || out[2 * i + 1] != want) mismatches++;
    }
  }
  CHECK(mismatches == 0);
  CHECK(v->pb.state == AX_PB_STATE_STOP);  // ran off the end
  AXFreeVoice(v);

  // ADPCM voice with a loop over one frame of constant 4s: it keeps playing.
  const uint8_t frame[8] = {0x02, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11};  // pred 0, scale 4
  ARStartDMA(ARAM_DIR_MRAM_TO_ARAM, reinterpret_cast<uintptr_t>(frame), at, 8);
  v = start_voice(at, 14, AX_PB_FORMAT_ADPCM, true);
  AXPBADPCMLOOP lp{0x02, 0, 0};
  AXSetVoiceAdpcmLoop(v, &lp);
  AXSetVoiceState(v, AX_PB_STATE_RUN);
  for (int f = 0; f < 4; f++) audio::detail::ax_frame(out);
  CHECK(v->pb.state == AX_PB_STATE_RUN);
  CHECK(out[0] == ve_unity(4) && out[2 * 100] == ve_unity(4));

  // volume ramp: from 0 towards 0x8000 over one frame
  AXPBMIX mix{};
  mix.vL = 0;
  mix.vDeltaL = 0x8000 / 160;
  AXSetVoiceMix(v, &mix);
  audio::detail::ax_frame(out);
  CHECK(out[0] == 0 && out[2 * 159] >= 2);
  AXSetVoiceState(v, AX_PB_STATE_STOP);
  AXFreeVoice(v);
}

static void test_mix() {
  MIXInit();
  AXVPB* v = AXAcquireVoice(15, nullptr, 0);
  MIXInitChannel(v, 0, 0, -960, -960, 64, 127, 0);
  // centre pan is -3.0 dB on both sides: floor(32768 * 10^(-30/200))
  CHECK(v->pb.mix.vL == 23197 && v->pb.mix.vR == 23197);
  CHECK(v->pb.mix.vS == 0 && v->pb.mix.vAuxAL == 0);
  CHECK(v->pb.ve.currentVolume == 0x7FFF);
  CHECK((v->pb.mixerCtrl & (AX_PB_MIXCTRL_L | AX_PB_MIXCTRL_R)) == (AX_PB_MIXCTRL_L | AX_PB_MIXCTRL_R));
  // hard left, then a ramp over one frame and the settled value on the next update
  MIXSetPan(v, 0);
  MIXUpdateSettings();
  CHECK(v->pb.mix.vL == 23197 && static_cast<s16>(v->pb.mix.vDeltaL) == (0x7FFF - 23197) / 160);
  CHECK(v->pb.mixerCtrl & AX_PB_MIXCTRL_RAMP);
  MIXUpdateSettings();
  CHECK(v->pb.mix.vL == 0x7FFF && v->pb.mix.vR == 0 && v->pb.mix.vDeltaL == 0);
  MIXSetInput(v, -60);  // -6 dB on the voice envelope, ramped
  MIXUpdateSettings();
  MIXUpdateSettings();
  CHECK(v->pb.ve.currentVolume == 16422);
  MIXReleaseChannel(v);
  AXFreeVoice(v);
}

static void test_axart() {
  CHECK(AXARTCents(0) == 1.0f);
  CHECK(AXARTCents(1200) == 2.0f);
  CHECK(AXARTCents(-1200) == 0.5f);
  CHECK(std::fabs(AXARTCents(700) - 1.498307f) < 1e-5f);
  CHECK(std::fabs(AXARTSine[16] - 1.0f) < 1e-6f && AXARTSquare[40] == -1.0f);
}

static void test_axfx_delay() {
  AXFX_DELAY d{};
  d.delay[0] = d.delay[1] = d.delay[2] = 15;  // ((15 - 5) * 32 + 159) / 160 = 2 frames, like the console
  d.output[0] = d.output[1] = d.output[2] = 100;
  CHECK(AXFXDelayInit(&d));
  CHECK(d.currentSize[0] == 2 && d.currentOutput[0] == 128 && d.currentFeedback[0] == 0);
  s32 l[160], r[160], s[160];
  AXFX_BUFFERUPDATE b{l, r, s};
  for (int f = 0; f < 3; f++) {
    for (int i = 0; i < 160; i++) l[i] = r[i] = s[i] = f == 0 ? 1000 : 0;
    AXFXDelayCallback(&b, &d);
    if (f < 2) CHECK(l[0] == 0);
    if (f == 2) CHECK(l[0] == 1000);
  }
  AXFXDelayShutdown(&d);
  d.delay[0] = d.delay[1] = d.delay[2] = 60;
  d.feedback[0] = 20;
  CHECK(AXFXDelayInit(&d));
  CHECK(d.currentSize[0] == 11 && d.currentFeedback[0] == 25);  // the game's aux B delay: 55 ms in the line
  AXFXDelayShutdown(&d);
}

// Feeds one impulse into channel 0 of an aux effect and returns the first `frames` frames of channel 0.
template <typename Callback>
static std::vector<s32> fx_impulse_response(Callback cb, void* fx, int frames, s32 impulse) {
  std::vector<s32> out;
  s32 l[160], r[160], s[160];
  AXFX_BUFFERUPDATE b{l, r, s};
  for (int f = 0; f < frames; f++) {
    for (int i = 0; i < 160; i++) l[i] = r[i] = s[i] = 0;
    if (f == 0) l[0] = impulse;
    cb(&b, fx);
    out.insert(out.end(), l, l + 160);
  }
  return out;
}

static int first_nonzero(const std::vector<s32>& v) {
  for (size_t i = 0; i < v.size(); i++)
    if (v[i] != 0) return static_cast<int>(i);
  return -1;
}

// The console's reverbs: an impulse comes back (all wet, coloration 0) after the pre-delay, the first comb and the
// all-passes, as 0.6 * 0.3 of the impulse, then decays through the damping low-pass (damping 0.5 -> 0.55).
static void test_axfx_reverb() {
  static AXFX_REVERBHI hi{};
  hi.coloration = 0.0f;
  hi.mix = 1.0f;
  hi.time = 2.0f;
  hi.damping = 0.5f;
  hi.preDelay = 0.0f;
  hi.crosstalk = 0.0f;
  CHECK(AXFXReverbHiInit(&hi));
  std::vector<s32> v = fx_impulse_response(AXFXReverbHiCallback, &hi, 16, 10000);
  CHECK(first_nonzero(v) == 1789 + 434 + 150 + 48);  // comb 1789, all-passes 433 + 1, 149 + 1, 47 + 1
  CHECK(v[2421] == 1800 && v[2422] == 989);
  AXFXReverbHiShutdown(&hi);
  hi.preDelay = 0.03f;  // console quirk: the high-quality reverb's pre-delay is one sample
  CHECK(AXFXReverbHiInit(&hi));
  v = fx_impulse_response(AXFXReverbHiCallback, &hi, 16, 10000);
  CHECK(first_nonzero(v) == 2422 && v[2422] == 1800);
  AXFXReverbHiShutdown(&hi);
  hi.time = 20.0f;  // out of range: Init fails, nothing allocated, the callback leaves the buffers alone
  CHECK(!AXFXReverbHiInit(&hi));
  v = fx_impulse_response(AXFXReverbHiCallback, &hi, 1, 10000);
  CHECK(v[0] == 10000);
  hi.time = 2.0f;
  hi.mix = 0.0f;  // all dry: 0.6 of the input, truncated
  CHECK(AXFXReverbHiInit(&hi));
  v = fx_impulse_response(AXFXReverbHiCallback, &hi, 1, 1000);
  CHECK(v[0] == 600 && v[1] == 0);
  AXFXReverbHiShutdown(&hi);

  static AXFX_REVERBSTD std{};
  std.coloration = 0.0f;
  std.mix = 1.0f;
  std.time = 2.0f;
  std.damping = 0.5f;
  std.preDelay = 0.0f;
  CHECK(AXFXReverbStdInit(&std));
  v = fx_impulse_response(AXFXReverbStdCallback, &std, 16, 10000);
  CHECK(first_nonzero(v) == 1789 + 434 + 150);  // comb 1789, all-passes 433 + 1 and 149 + 1
  CHECK(v[2373] == 1800);
  AXFXReverbStdShutdown(&std);
  std.preDelay = 0.001f;  // 32 samples; the ring delays by 31
  CHECK(AXFXReverbStdInit(&std));
  v = fx_impulse_response(AXFXReverbStdCallback, &std, 16, 10000);
  CHECK(first_nonzero(v) == 2373 + 31 && v[2404] == 1800);
  AXFXReverbStdShutdown(&std);
}

// The console's chorus with no variation reads at a step of 1 through the filter row 0 (3195, 26287, 3329, -32) / 32768.
static void test_axfx_chorus() {
  static AXFX_CHORUS c{};
  c.baseDelay = 5;
  c.variation = 0;
  c.period = 500;
  CHECK(AXFXChorusInit(&c));
  s32 l[160], r[160], s[160];
  AXFX_BUFFERUPDATE b{l, r, s};
  for (int f = 0; f < 3; f++) {
    for (int i = 0; i < 160; i++) l[i] = r[i] = s[i] = 10000;
    AXFXChorusCallback(&b, &c);
  }
  bool all = true;
  for (int i = 0; i < 160; i++) all = all && l[i] == 10003 && r[i] == 10003 && s[i] == 10003;
  CHECK(all);
  AXFXChorusShutdown(&c);
}

// Aux returns come back two AX frames (10 ms) after the frame whose aux bus they processed, and the DSP's
// compressor (on by default) ducks main L/R when a frame goes above 0x8000.
static int g_aux_frames = 0;
static void test_aux_and_compressor() {
  drain_depop();
  g_aux_frames = 0;
  AXRegisterAuxACallback(
      [](void* data, void*) {
        s32* const* b = static_cast<s32* const*>(data);
        for (int i = 0; i < 160; i++) b[0][i] = g_aux_frames == 0 ? 1000 : g_aux_frames == 1 ? 40000 : 1000;
        g_aux_frames++;
      },
      nullptr);
  int16_t out[5][audio::kAxFrame * 2];
  for (int f = 0; f < 5; f++) audio::detail::ax_frame(out[f]);
  AXRegisterAuxACallback(nullptr, nullptr);
  CHECK(out[0][0] == 0 && out[1][0] == 0 && out[1][2 * 159] == 0);
  CHECK(out[2][0] == 1000 && out[2][2 * 159] == 1000 && out[2][1] == 0);  // L only
  // frame 3: 40000 -> attack ramp from 0 dB to -4 dB (clamped to 16 bits at its start)
  CHECK(out[3][0] == 32767 && out[3][2 * 159] == (40000 * 20675) >> 15);
  // frame 4: first release ramp (-4 dB to -3.6 dB)
  CHECK(out[4][0] == (1000 * 20681) >> 15 && out[4][2 * 159] == (1000 * 21649) >> 15);
  // the console's table (main.dol 0x80124800): 21 ramps x 160 gains
  uint64_t sum = 0;
  uint32_t hash = 0;
  for (int r = 0; r < 21; r++)
    for (int i = 0; i < 160; i++) {
      const uint16_t g = audio::detail::compressor_gain(r, i);
      sum += g;
      hash = hash * 31 + g;
    }
  CHECK(sum == 83060079 && hash == 0x74FD5E41u);
}

// Load test: all 64 voices (looping ADPCM, 4-tap SRC, MIX channels with an aux A send) and a
// high-quality reverb on aux A, one second of AX frames through the 48 kHz output path.
static void test_mixer_load() {
  std::vector<uint8_t> adpcm(0x10000);
  std::mt19937 rng(7);
  for (size_t i = 0; i < adpcm.size(); i++) adpcm[i] = static_cast<uint8_t>(rng());
  for (size_t i = 0; i < adpcm.size(); i += 8) adpcm[i] = static_cast<uint8_t>((rng() % 8) << 4 | 9);  // headers
  const u32 at = 0x400000;
  ARStartDMA(ARAM_DIR_MRAM_TO_ARAM, reinterpret_cast<uintptr_t>(adpcm.data()), at, static_cast<u32>(adpcm.size()));
  MIXInit();
  static AXFX_REVERBHI rev{};
  rev.coloration = 0.5f;
  rev.mix = 0.5f;
  rev.time = 2.0f;
  rev.damping = 0.5f;
  rev.preDelay = 0.05f;
  rev.crosstalk = 0.3f;
  CHECK(AXFXReverbHiInit(&rev));
  AXRegisterAuxACallback(AXFXReverbHiCallback, &rev);
  std::vector<AXVPB*> voices;
  for (int i = 0; i < AX_MAX_VOICES; i++) {
    AXVPB* v = start_voice(at, static_cast<u32>(adpcm.size() / 8 * 14), AX_PB_FORMAT_ADPCM, true);
    if (!v) break;
    int16_t coefs[16];
    for (int k = 0; k < 16; k++) coefs[k] = static_cast<int16_t>(k & 1 ? -700 : 1500);
    AXPBADPCM a{};
    for (int k = 0; k < 16; k++) a.a[k / 2][k % 2] = static_cast<u16>(coefs[k]);
    a.pred_scale = adpcm[0];
    AXSetVoiceAdpcm(v, &a);
    AXSetVoiceSrcType(v, AX_SRC_TYPE_4TAP_16K);
    AXSetVoiceSrcRatio(v, 0.5f + 0.01f * static_cast<float>(i));
    MIXInitChannel(v, 0, -60, -100, -960, i * 2, 127, -120);
    AXSetVoiceState(v, AX_PB_STATE_RUN);
    voices.push_back(v);
  }
  CHECK(voices.size() == AX_MAX_VOICES);
  size_t got = 0;
  audio::set_capture([&](const int16_t*, size_t n) { got += n; });
  const auto t0 = std::chrono::steady_clock::now();
  for (int f = 0; f < 200; f++) {
    MIXUpdateSettings();
    audio::run_frames(1);
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  audio::set_capture({});
  std::printf("load: %zu voices + reverb, 1 s of audio (%zu output frames) mixed in %.1f ms\n", voices.size(), got, ms);
  CHECK(got == 48000);
  CHECK(ms < 250.0);
  for (AXVPB* v : voices) {
    AXSetVoiceState(v, AX_PB_STATE_STOP);
    MIXReleaseChannel(v);
    AXFreeVoice(v);
  }
  AXRegisterAuxACallback(nullptr, nullptr);
  AXFXReverbHiShutdown(&rev);
}

// Minimal ADX encoder for the round trip: greedy per block, picks the best of a few scales.
static void adx_encode_block(const int16_t* x, int32_t& h1, int32_t& h2, int32_t c1, int32_t c2, uint8_t* blk) {
  int best_scale = 1;
  double best_err = 1e300;
  for (int scale = 1; scale < 4096; scale = scale < 16 ? scale + 1 : scale * 9 / 8) {
    int32_t a = h1, b = h2;
    double err = 0;
    for (int i = 0; i < 32; i++) {
      const int32_t pred = (c1 * a + c2 * b) >> 12;
      int q = static_cast<int>(std::lround(static_cast<double>(x[i] - pred) / scale));
      q = q < -8 ? -8 : q > 7 ? 7 : q;
      int32_t y = q * scale + pred;
      y = y < -32768 ? -32768 : y > 32767 ? 32767 : y;
      err += static_cast<double>(y - x[i]) * (y - x[i]);
      b = a;
      a = y;
    }
    if (err < best_err) {
      best_err = err;
      best_scale = scale;
    }
  }
  blk[0] = static_cast<uint8_t>(best_scale >> 8);
  blk[1] = static_cast<uint8_t>(best_scale);
  std::memset(blk + 2, 0, 16);
  for (int i = 0; i < 32; i++) {
    const int32_t pred = (c1 * h1 + c2 * h2) >> 12;
    int q = static_cast<int>(std::lround(static_cast<double>(x[i] - pred) / best_scale));
    q = q < -8 ? -8 : q > 7 ? 7 : q;
    int32_t y = q * best_scale + pred;
    y = y < -32768 ? -32768 : y > 32767 ? 32767 : y;
    blk[2 + i / 2] |= static_cast<uint8_t>((q & 0xF) << ((i & 1) ? 0 : 4));
    h2 = h1;
    h1 = y;
  }
}

static void test_adx_roundtrip() {
  const int n = 32 * 200;
  std::vector<uint8_t> file(0x24, 0);
  const uint8_t hdr[0x14] = {0x80, 0x00, 0x00, 0x20, 3, 18, 4, 1, 0x00, 0x00, 0xAC, 0x44, 0x00, 0x00, 0x19, 0x00, 0x01, 0xF4, 3, 0};
  std::memcpy(file.data(), hdr, sizeof hdr);
  std::memcpy(file.data() + 0x1E, "(c)CRI", 6);
  fzgx::port::cri::StreamHeader h;
  CHECK(fzgx::port::cri::parse_header(file.data(), file.size(), h));
  CHECK(h.rate == 44100 && h.total_samples == 6400 && h.data_offset == 0x24 && !h.loop);
  // predictor coefficients as the decoder derives them
  const double a = std::sqrt(2.0) - std::cos(2.0 * 3.141592653589793 * 500 / 44100.0), b = std::sqrt(2.0) - 1.0;
  const double c = (a - std::sqrt((a + b) * (a - b))) / b;
  const int32_t c1 = static_cast<int32_t>(c * 8192.0), c2 = static_cast<int32_t>(c * c * -4096.0);
  std::vector<int16_t> x(n);
  for (int i = 0; i < n; i++) x[i] = static_cast<int16_t>(12000.0 * std::sin(i * 0.031) + 3000.0 * std::sin(i * 0.17));
  int32_t h1 = 0, h2 = 0;
  for (int blk = 0; blk < n / 32; blk++) {
    uint8_t buf[18];
    adx_encode_block(&x[blk * 32], h1, h2, c1, c2, buf);
    file.insert(file.end(), buf, buf + 18);
  }
  std::vector<int16_t> pcm;
  CHECK(fzgx::port::cri::decode_file(file, h, pcm));
  CHECK(pcm.size() == static_cast<size_t>(n));
  double sig = 0, err = 0;
  for (int i = 0; i < n && i < static_cast<int>(pcm.size()); i++) {
    sig += static_cast<double>(x[i]) * x[i];
    err += static_cast<double>(pcm[i] - x[i]) * (pcm[i] - x[i]);
  }
  const double snr = 10.0 * std::log10(sig / (err + 1e-9));
  std::printf("ADX round trip SNR %.1f dB\n", snr);
  CHECK(snr > 25.0);
}

static void test_ahx_filterbank() {
  fzgx::port::cri::AhxDecoder enc, dec;
  std::mt19937 rng(1234);
  std::uniform_real_distribution<float> uni(-0.5f, 0.5f);
  const int slots = 200;
  std::vector<float> in(slots * 32), out(slots * 32);
  for (size_t i = 0; i < in.size(); i++) in[i] = uni(rng) * 0.5f + 0.3f * std::sin(i * 0.01f);
  for (int s = 0; s < slots; s++) {
    float sb[32];
    enc.analyze(&in[s * 32], sb);
    dec.synthesize(sb, &out[s * 32]);
  }
  double best = -100;
  int best_delay = 0;
  for (int delay = 0; delay < 1024; delay++) {
    double sig = 0, err = 0;
    for (int i = 2000; i < slots * 32 - 1100; i++) {
      sig += static_cast<double>(in[i]) * in[i];
      const double e = out[i + delay] - in[i];
      err += e * e;
    }
    const double snr = 10.0 * std::log10(sig / (err + 1e-20));
    if (snr > best) {
      best = snr;
      best_delay = delay;
    }
  }
  double xy = 0, xx = 0;
  for (int i = 2000; i < slots * 32 - 1100; i++) {
    xy += static_cast<double>(in[i]) * out[i + best_delay];
    xx += static_cast<double>(in[i]) * in[i];
  }
  std::printf("AHX filter bank reconstruction %.1f dB at delay %d (gain %.4f)\n", best, best_delay, xy / xx);
  CHECK(best > 50.0);
}

// Streams real files through the DVD layer when FZGX_DATA points at an extracted data folder.
static void test_adxt_streaming() {
  ADXT_Init();
  ADXT_EntryErrFunc(nullptr, nullptr);
  ADXT h = ADXT_Create(2, nullptr, 0);
  CHECK(h != nullptr);
  double energy = 0;
  size_t frames = 0;
  audio::set_capture([&](const int16_t* lr, size_t n) {
    for (size_t i = 0; i < 2 * n; i++) energy += static_cast<double>(lr[i]) * lr[i];
    frames += n;
  });
  auto run = [&](int game_frames) {
    for (int i = 0; i < game_frames; i++) {
      ADXM_ExecMain();
      safe_point();
      audio::run_frames(i % 3 == 2 ? 4 : 3);  // 16.7 ms of AX frames per game frame on average
    }
  };
  // music: header, buffering, playback (looping file)
  ADXT_StartFname(h, "/snd/adx_bgm/ptown.adx");
  run(5);
  CHECK(ADXT_GetStat(h) == ADXT_STAT_PLAYING);
  CHECK(ADXT_GetSfreq(h) == 44100 && ADXT_GetNumChan(h) == 2);
  energy = 0;
  run(120);
  const double music_rms = std::sqrt(energy / (2.0 * static_cast<double>(frames ? frames : 1)));
  ADXT_SetOutVol(h, -960);
  energy = 0;
  run(1);
  const double muted_first = energy;
  energy = 0;
  run(10);
  const double muted = energy;
  std::printf("muted: first game frame %.0f, then %.0f\n", muted_first, muted);
  ADXT_Stop(h);
  CHECK(ADXT_GetStat(h) == ADXT_STAT_STOP);
  // voice: AHX needs AHX attached; plays to the end (3.5 s)
  ADXT_SetOutVol(h, 0);
  ADXT_AttachAHX(h, nullptr, 0);
  ADXT_StartFname(h, "/snd/ahx/arrow_1.ahx");
  int n = 0;
  while (ADXT_GetStat(h) != ADXT_STAT_PLAYEND && n++ < 400) run(1);
  CHECK(ADXT_GetStat(h) == ADXT_STAT_PLAYEND);
  std::printf("ADXT: music rms %.0f, muted energy %.0f, voice ended after %d game frames\n", music_rms, muted, n);
  CHECK(music_rms > 500.0 && muted < 1e6 && n > 200 && n < 260);
  ADXT_Destroy(h);
  audio::set_capture({});
}

// A sasnd sound-effect wave played by an AX voice set up the way the game's key-on code does it
// (fn_8005DCEC: ADPCM addresses = ARAM byte address * 2 + relative address, AXPBADPCM and
// AXPBADPCMLOOP straight from the bank entry) equals a direct decode, through the loop jump.
static void test_gcax_bank_voice(const char* data) {
  std::vector<uint8_t> file;
  {
    std::FILE* f = std::fopen((std::string(data) + "/files/snd/normal_se/PACK0.bin").c_str(), "rb");
    CHECK(f != nullptr);
    if (!f) return;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) file.insert(file.end(), buf, buf + n);
    std::fclose(f);
  }
  gcax::Bank bank;
  CHECK(gcax::parse(file.data(), file.size(), bank));
  CHECK(bank.waves.size() > 30);
  if (bank.waves.size() <= 30) return;
  const gcax::Wave& w = bank.waves[30];  // looping ADPCM sound effect (loop from sample 4)
  CHECK(w.format() == gcax::Format::kAdpcm && w.loop());
  const u32 aram_at = 0x200000;
  ARStartDMA(ARAM_DIR_MRAM_TO_ARAM, reinterpret_cast<uintptr_t>(bank.pcmd), aram_at, bank.pcmd_size);
  const u8* aram = audio::detail::aram();

  AXVPB* v = AXAcquireVoice(15, nullptr, 0);
  CHECK(v != nullptr);
  if (!v) return;
  const u32 base = (aram_at + w.offset) * 2;
  const u32 cur = base + 2, loop = base + w.loop_start, end = base + w.end;
  AXPBADDR addr{};
  addr.loopFlag = AXPBADDR_LOOP_ON;
  addr.format = AX_PB_FORMAT_ADPCM;
  addr.loopAddressHi = static_cast<u16>(loop >> 16);
  addr.loopAddressLo = static_cast<u16>(loop);
  addr.endAddressHi = static_cast<u16>(end >> 16);
  addr.endAddressLo = static_cast<u16>(end);
  addr.currentAddressHi = static_cast<u16>(cur >> 16);
  addr.currentAddressLo = static_cast<u16>(cur);
  AXSetVoiceAddr(v, &addr);
  AXPBADPCM adpcm{};
  for (int k = 0; k < 16; k++) adpcm.a[k / 2][k % 2] = static_cast<u16>(w.coefs[k]);
  adpcm.gain = w.gain;
  adpcm.pred_scale = w.ps;
  adpcm.yn1 = w.yn1;
  adpcm.yn2 = w.yn2;
  AXSetVoiceAdpcm(v, &adpcm);
  AXPBADPCMLOOP lp{w.lps, w.lyn1, w.lyn2};
  AXSetVoiceAdpcmLoop(v, &lp);
  AXSetVoiceSrcType(v, AX_SRC_TYPE_NONE);
  AXPBMIX mix{};
  mix.vL = mix.vR = 0x8000;
  AXSetVoiceMix(v, &mix);
  AXPBVE ve{0x7FFF, 0};
  AXSetVoiceVe(v, &ve);
  drain_depop();
  AXSetVoiceState(v, AX_PB_STATE_RUN);

  // reference: walk the nibble addresses like the DSP (header at every frame start; at the end
  // address jump to the loop address and reload pred_scale/history from the loop block)
  const u32 total = gcax::sample_count(w) + 3000;
  std::vector<int16_t> want(total);
  u32 a = cur;
  u16 ps = w.ps;
  int16_t y1 = static_cast<int16_t>(w.yn1), y2 = static_cast<int16_t>(w.yn2);
  for (u32 i = 0; i < total; i++) {
    if ((a & 15) == 0) {
      ps = aram[a >> 1];
      a += 2;
    }
    const u8 b = aram[a >> 1];
    want[i] = audio::dsp_adpcm_sample((a & 1) ? (b & 0xF) : (b >> 4), ps, w.coefs, y1, y2);
    if (a == end) {
      a = loop;
      ps = w.lps;
      y1 = static_cast<int16_t>(w.lyn1);
      y2 = static_cast<int16_t>(w.lyn2);
    } else {
      a++;
    }
  }
  int16_t out[audio::kAxFrame * 2];
  u32 mismatches = 0, first_bad = total;
  for (u32 f = 0; f * audio::kAxFrame < total; f++) {
    audio::detail::ax_frame(out);
    for (int i = 0; i < audio::kAxFrame && f * audio::kAxFrame + i < total; i++) {
      const u32 n = f * audio::kAxFrame + i;
      if (out[2 * i] != ve_unity(want[n]) || out[2 * i + 1] != ve_unity(want[n])) {
        if (!mismatches) first_bad = n;
        mismatches++;
      }
    }
  }
  std::printf("sasnd bank wave through AX: %u samples (loop at %u), %u mismatches (first at %u)\n", total,
              gcax::sample_count(w), mismatches, first_bad);
  CHECK(mismatches == 0);
  CHECK(v->pb.state == AX_PB_STATE_RUN);
  AXSetVoiceState(v, AX_PB_STATE_STOP);
  AXFreeVoice(v);
}

// The decision of check_output_device (pure): which device the sound card's stream should be open on.
static void test_choose_output_device() {
  using audio::detail::choose_output_device;
  using audio::detail::kDefaultOutputDevice;
  using audio::detail::OutputDevice;
  const std::vector<OutputDevice> both = {{5, "Speakers"}, {7, "External DAC"}};
  const std::vector<OutputDevice> speakers = {{5, "Speakers"}};
  // the system's default: always the default (SDL follows Windows itself)
  CHECK(choose_output_device("", kDefaultOutputDevice, both, 0) == kDefaultOutputDevice);
  // the chosen device at the start (nothing open yet), and while it plays: it stays (start-up ADDED events)
  CHECK(choose_output_device("External DAC", 0, both, 0) == 7);
  CHECK(choose_output_device("External DAC", 7, both, 0) == 7);
  // unplugged: the default device; a second REMOVED event: it stays on the default
  CHECK(choose_output_device("External DAC", 7, speakers, 0) == kDefaultOutputDevice);
  CHECK(choose_output_device("External DAC", kDefaultOutputDevice, speakers, 0) == kDefaultOutputDevice);
  // plugged in again under a new id: that one; another device came: nothing changes
  CHECK(choose_output_device("External DAC", kDefaultOutputDevice, {{5, "Speakers"}, {9, "External DAC"}}, 0) == 9);
  CHECK(choose_output_device("External DAC", 7, {{5, "Speakers"}, {7, "External DAC"}, {11, "Headset"}}, 0) == 7);
  // two devices of one name: the one it plays on stays; from the default the last one (as the start)
  CHECK(choose_output_device("External DAC", 7, {{7, "External DAC"}, {8, "External DAC"}}, 0) == 7);
  CHECK(choose_output_device("External DAC", 8, {{7, "External DAC"}, {8, "External DAC"}}, 0) == 8);
  CHECK(choose_output_device("External DAC", kDefaultOutputDevice, {{7, "External DAC"}, {8, "External DAC"}}, 0) == 8);
  // a device whose opening just failed is not tried again yet (the default plays on)
  CHECK(choose_output_device("External DAC", kDefaultOutputDevice, both, 7) == kDefaultOutputDevice);
  // the name is the identity: a device under another name (another USB port, renamed by Windows) is not it
  CHECK(choose_output_device("External DAC", kDefaultOutputDevice, {{12, "2- External DAC"}}, 0) ==
        kDefaultOutputDevice);
}

// The sound card chosen by its name follows the devices that come and go (audio_port.h check_output_device), on SDL's
// silent "dummy" driver, which lists one playback device: a test list stands for the devices connected now (a device
// "unplugged" or "plugged in" without hardware), and SDL device events are pushed as Windows would send them.
static int test_device_switch() {
  SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
  if (!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_EVENTS) || std::string(SDL_GetCurrentAudioDriver()) != "dummy") {
    std::printf("SDL's dummy audio driver is not available: device switch test skipped\n");
    return 0;
  }
  const std::vector<std::string> names = audio::output_devices();
  if (names.empty()) {
    std::printf("SDL's dummy audio driver lists no playback device: device switch test skipped\n");
    return 0;
  }
  int count = 0;
  SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
  const uint32_t real_id = count > 0 ? ids[count - 1] : 0;
  SDL_free(ids);
  const std::string chosen = names.back();  // "System audio playback device"
  InitOptions opt;
  opt.arena_size = 1u << 20;
  init(opt);  // real time: the dummy device takes sound at its own pace
  using audio::OutputRoute;
  // the sound card's device keeps asking for sound (the dummy driver every ~21 ms; up to 2 s on a busy PC)
  const auto takes = [] {
    const int64_t before = audio::detail::device_frames_requested();
    for (int waited = 0; waited < 2000; waited += 10) {
      SDL_Delay(10);
      if (audio::detail::device_frames_requested() > before) return true;
    }
    return false;
  };
  const auto still = [] {  // ... and asks for nothing while the sound is paused (200 ms)
    const int64_t before = audio::detail::device_frames_requested();
    SDL_Delay(200);
    return audio::detail::device_frames_requested() == before;
  };
  const auto pump = [] {  // the game's event pump: SDL's events, then the check
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
    }
    audio::check_output_device();
  };
  const auto push = [](SDL_EventType type, uint32_t which) {  // a device event as Windows sends it through SDL
    SDL_Event e;
    SDL_zero(e);
    e.type = type;
    e.adevice.which = which;
    SDL_PushEvent(&e);
  };
  const std::vector<audio::detail::OutputDevice> connected = {{real_id, chosen}};
  const std::vector<audio::detail::OutputDevice> unplugged = {};
  // a device chosen by name that is not connected at the start: the default device plays
  audio::detail::set_output_devices_for_test([&] { return unplugged; });
  audio::set_output_device(chosen);
  audio::init(false);
  CHECK(audio::output_info().sound_card);
  CHECK(audio::output_route() == OutputRoute::default_instead);
  CHECK(takes());
  pump();  // (the start's own device events: nothing changes)
  CHECK(audio::output_route() == OutputRoute::default_instead);
  // ... and it is plugged in during play: the sound moves to it by itself
  audio::detail::set_output_devices_for_test([&] { return connected; });
  push(SDL_EVENT_AUDIO_DEVICE_ADDED, real_id);
  pump();
  CHECK(audio::output_route() == OutputRoute::chosen);
  CHECK(audio::output_info().switches == 1);
  CHECK(takes());
  // unplugged during play (two REMOVED events at once, as a real unplug logged): the default device plays, once
  audio::detail::set_output_devices_for_test([&] { return unplugged; });
  push(SDL_EVENT_AUDIO_DEVICE_REMOVED, real_id);
  push(SDL_EVENT_AUDIO_DEVICE_REMOVED, real_id);
  pump();
  CHECK(audio::output_route() == OutputRoute::default_instead);
  CHECK(audio::output_info().switches == 2);
  CHECK(audio::output_route_text().find("is not connected") != std::string::npos);
  CHECK(takes());
  pump();  // nothing came or went since: nothing to do
  CHECK(audio::output_info().switches == 2);
  // another device came: it stays on the default
  push(SDL_EVENT_AUDIO_DEVICE_ADDED, 4242);
  pump();
  CHECK(audio::output_route() == OutputRoute::default_instead && audio::output_info().switches == 2);
  // plugged in again while the game is paused (the in-game menu): it moves, the new stream stays paused
  audio::set_paused(true);
  audio::detail::set_output_devices_for_test([&] { return connected; });
  pump();
  CHECK(audio::output_route() == OutputRoute::chosen && audio::output_info().switches == 3);
  CHECK(still());
  audio::set_paused(false);
  CHECK(takes());
  // a device of the chosen name that does not open (Windows still sets it up): the default plays, tried again later
  audio::detail::set_output_devices_for_test([&] { return std::vector<audio::detail::OutputDevice>{{4243, chosen}}; });
  pump();
  CHECK(audio::output_route() == OutputRoute::default_open_failed);
  CHECK(takes());
  pump();  // (not again at once)
  CHECK(audio::output_route() == OutputRoute::default_open_failed);
  // it comes back under its real id: it plays there
  audio::detail::set_output_devices_for_test([&] { return connected; });
  pump();
  CHECK(audio::output_route() == OutputRoute::chosen);
  CHECK(takes());
  // the system's default chosen: nothing follows by hand (SDL does it), whatever comes or goes
  audio::set_output_device("");
  CHECK(audio::output_route() == OutputRoute::system_default);
  const uint64_t switches = audio::output_info().switches;
  audio::detail::set_output_devices_for_test([&] { return unplugged; });
  pump();
  CHECK(audio::output_route() == OutputRoute::system_default && audio::output_info().switches == switches);
  CHECK(takes());
  audio::detail::set_output_devices_for_test({});
  audio::shutdown();
  CHECK(audio::output_route() == OutputRoute::none);
  SDL_Quit();
  return failures;
}

int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]) == "device-switch") {
    const int f = test_device_switch();
    std::printf("%s\n", f ? "device switch: FAILED" : "device switch: ok");
    return f ? 1 : 0;
  }
  InitOptions opt;
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  const char* data = std::getenv("FZGX_DATA");
  if (data) opt.data_dir = data;
  init(opt);
  audio::init(true);
  audio::check_output_device();  // (headless: no sound card, nothing to follow)
  CHECK(audio::output_route() == audio::OutputRoute::none);
  test_choose_output_device();
  AXInit();
  test_dsp_adpcm();
  test_ar();
  test_ax_voices();
  test_mix();
  test_axart();
  test_axfx_delay();
  test_axfx_reverb();
  test_axfx_chorus();
  test_aux_and_compressor();
  test_mixer_load();
  test_adx_roundtrip();
  test_ahx_filterbank();
  if (data && fzgx::data_folder_is_valid(data)) {
    DVDInit();
    test_adxt_streaming();
    test_gcax_bank_voice(data);
  } else {
    std::printf("FZGX_DATA not set to a data folder: ADXT streaming test skipped\n");
  }
  shutdown();
  if (failures) {
    std::fprintf(stderr, "%d failures\n", failures);
    return 1;
  }
  std::printf("audio: all tests passed\n");
  return 0;
}
