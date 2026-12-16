// AXFX natively: the aux-bus effects (standard / high-quality reverb, chorus, delay) of the console
// library (Nintendo SDK AXFX in main.dol 0x80023684-0x80025D50), with its signal paths, constants,
// parameter checks and quirks:
//
// - Reverb (std 0x800244C8-0x80024E3C, hi 0x80023684-0x800243C4): per channel two (std) or three (hi)
//   feedback combs of 1789, 1999 (, 2333) samples, summed, then all-passes of 433, 149 (, 47/73/67)
//   samples with the coloration as coefficient and a one-pole low-pass (y = 0.3 x + damping' y) after
//   the first (std) or second (hi) all-pass, damping' = 1 - (0.05 + 0.8 * max(damping, 0.05)). The
//   aux return is level * 0.6 * wet + (0.6 - level * 0.6) * dry, i.e. it also carries part of the dry
//   aux send. Invalid parameters make Init fail (nothing is allocated); there is no clamping.
// - The high-quality reverb's pre-delay is effectively one sample: its loop stores the advanced
//   pre-delay pointer through the wrong base register (into the delay line itself, main.dol
//   0x80023E78), so the pointer in the work area never moves and every sample swaps with the first
//   entry of the line. Kept. The standard reverb's pre-delay works; its ring wraps one entry early,
//   so it delays by preDelayTime - 1 samples.
// - Chorus (0x80024E6C-0x80025854): the last three frames of each channel are re-read with a 4-tap
//   filter at a read step of 1 +- variation that changes sign every `period`; the filter phase comes
//   from the wrong bits of the read position (rlwinm by 7 instead of 11 at 0x80024F18), which leaves
//   only the first 8 of the 128 phases in use. Kept.
// - Delay (0x80025854-0x80025CFC): a frame-granular feedback delay; a line holds
//   ((delay - 5) * 32 + 159) / 160 frames.
//
// Arithmetic follows the console's single-precision operations; a fused multiply-add (fmadds) is
// computed in double and rounded once to float (exact for the product of two floats), conversions
// to integers truncate (fctiwz) or round to nearest (fctiw) like the console, saturating.
#include "dolphin/axfx.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "audio_port.h"
#include "dolphin/os.h"

namespace {

constexpr int kFrame = AX_IN_SAMPLES_PER_FRAME;  // 160 samples per 5 ms

void* default_alloc(u32 size) { return std::malloc(size); }
void default_free(void* p) { std::free(p); }

AXFXAllocFunc g_alloc = default_alloc;
AXFXFreeFunc g_free = default_free;

template <typename T>
T* alloc_array(u32 count) {
  auto* p = static_cast<T*>(g_alloc(count * static_cast<u32>(sizeof(T))));
  if (p) std::memset(p, 0, count * sizeof(T));
  return p;
}

void release(void* p) {
  if (p) g_free(p);
}

// fmadds / fnmsubs: one rounding to single precision.
inline f32 madd(f32 a, f32 b, f32 c) { return static_cast<f32>(static_cast<f64>(a) * b + c); }
inline f32 nmsub(f32 a, f32 b, f32 c) { return static_cast<f32>(c - static_cast<f64>(a) * b); }

// fctiwz (truncate) and fctiw (round to nearest even), saturating like the console.
inline s32 trunc_s32(f32 v) {
  if (!(v > -2147483648.0f)) return INT32_MIN;  // also NaN
  if (v >= 2147483648.0f) return INT32_MAX;
  return static_cast<s32>(v);
}
inline s32 round_s32(f32 v) { return trunc_s32(std::nearbyint(v)); }

// The SDK's 4-tap filter of the chorus (main.dol 0x80128190: 128 phases x 4 taps, stored as floats
// that are all multiples of 1/32768).
constexpr s16 kChorusCoef[128][4] = {
    {3195, 26287, 3329, -32},   {3064, 26281, 3467, -34},   {2936, 26270, 3608, -38},   {2811, 26253, 3751, -42},
    {2688, 26230, 3897, -46},   {2568, 26202, 4046, -50},   {2451, 26169, 4199, -54},   {2338, 26130, 4354, -58},
    {2227, 26085, 4512, -63},   {2120, 26035, 4673, -67},   {2015, 25980, 4837, -72},   {1912, 25919, 5004, -76},
    {1813, 25852, 5174, -81},   {1716, 25780, 5347, -87},   {1622, 25704, 5522, -92},   {1531, 25621, 5701, -98},
    {1442, 25533, 5882, -103},  {1357, 25440, 6066, -109},  {1274, 25342, 6253, -115},  {1193, 25239, 6442, -121},
    {1115, 25131, 6635, -127},  {1040, 25018, 6830, -133},  {967, 24899, 7027, -140},   {897, 24776, 7227, -146},
    {829, 24648, 7430, -153},   {764, 24516, 7635, -159},   {701, 24379, 7842, -166},   {641, 24237, 8052, -174},
    {583, 24091, 8264, -181},   {526, 23940, 8478, -187},   {472, 23785, 8695, -194},   {420, 23626, 8914, -202},
    {371, 23462, 9135, -209},   {324, 23295, 9358, -215},   {279, 23123, 9583, -222},   {236, 22948, 9809, -230},
    {194, 22769, 10038, -237},  {154, 22586, 10269, -243},  {117, 22399, 10501, -250},  {81, 22208, 10735, -258},
    {47, 22015, 10970, -265},   {15, 21818, 11206, -271},   {-16, 21618, 11444, -277},  {-44, 21415, 11684, -283},
    {-71, 21208, 11924, -290},  {-97, 20999, 12166, -296},  {-121, 20786, 12409, -302}, {-143, 20571, 12653, -306},
    {-163, 20354, 12898, -311}, {-183, 20134, 13143, -316}, {-201, 19911, 13389, -321}, {-218, 19686, 13635, -325},
    {-234, 19459, 13882, -328}, {-248, 19230, 14130, -332}, {-261, 18998, 14377, -335}, {-273, 18765, 14625, -337},
    {-284, 18531, 14873, -339}, {-294, 18295, 15121, -341}, {-302, 18057, 15369, -341}, {-310, 17817, 15617, -341},
    {-317, 17577, 15864, -340}, {-323, 17335, 16111, -340}, {-328, 17092, 16357, -338}, {-332, 16848, 16603, -336},
    {-336, 16603, 16848, -332}, {-338, 16357, 17092, -328}, {-340, 16111, 17335, -323}, {-340, 15864, 17577, -317},
    {-341, 15617, 17817, -310}, {-341, 15369, 18057, -302}, {-341, 15121, 18295, -294}, {-339, 14873, 18531, -284},
    {-337, 14625, 18765, -273}, {-335, 14377, 18998, -261}, {-332, 14130, 19230, -248}, {-328, 13882, 19459, -234},
    {-325, 13635, 19686, -218}, {-321, 13389, 19911, -201}, {-316, 13143, 20134, -183}, {-311, 12898, 20354, -163},
    {-306, 12653, 20571, -143}, {-302, 12409, 20786, -121}, {-296, 12166, 20999, -97},  {-290, 11924, 21208, -71},
    {-283, 11684, 21415, -44},  {-277, 11444, 21618, -16},  {-271, 11206, 21818, 15},   {-265, 10970, 22015, 47},
    {-258, 10735, 22208, 81},   {-250, 10501, 22399, 117},  {-243, 10269, 22586, 154},  {-237, 10038, 22769, 194},
    {-230, 9809, 22948, 236},   {-222, 9583, 23123, 279},   {-215, 9358, 23295, 324},   {-209, 9135, 23462, 371},
    {-202, 8914, 23626, 420},   {-194, 8695, 23785, 472},   {-187, 8478, 23940, 526},   {-181, 8264, 24091, 583},
    {-174, 8052, 24237, 641},   {-166, 7842, 24379, 701},   {-159, 7635, 24516, 764},   {-153, 7430, 24648, 829},
    {-146, 7227, 24776, 897},   {-140, 7027, 24899, 967},   {-133, 6830, 25018, 1040},  {-127, 6635, 25131, 1115},
    {-121, 6442, 25239, 1193},  {-115, 6253, 25342, 1274},  {-109, 6066, 25440, 1357},  {-103, 5882, 25533, 1442},
    {-98, 5701, 25621, 1531},   {-92, 5522, 25704, 1622},   {-87, 5347, 25780, 1716},   {-81, 5174, 25852, 1813},
    {-76, 5004, 25919, 1912},   {-72, 4837, 25980, 2015},   {-67, 4673, 26035, 2120},   {-63, 4512, 26085, 2227},
    {-58, 4354, 26130, 2338},   {-54, 4199, 26169, 2451},   {-50, 4046, 26202, 2568},   {-46, 3897, 26230, 2688},
    {-42, 3751, 26253, 2811},   {-38, 3608, 26270, 2936},   {-34, 3467, 26281, 3064},   {-32, 3329, 26287, 3195},
};

// ---- reverb -------------------------------------------------------------------------------------

constexpr s32 kRevHiComb[3] = {1789, 1999, 2333};
constexpr s32 kRevHiAllPass[2] = {433, 149};
constexpr s32 kRevHiAllPassLast[3] = {47, 73, 67};  // the third all-pass of channel 0, 1, 2
constexpr s32 kRevStdComb[2] = {1789, 1999};
constexpr s32 kRevStdAllPass[2] = {433, 149};

// A line of `delay` samples: length delay + 2, the read position two entries after the write position.
bool line_create(AXFX_REVERB_DELAYLINE* d, s32 delay) {
  d->length = delay + 2;
  d->inputs = alloc_array<f32>(static_cast<u32>(d->length));
  d->lastOutput = 0.0f;
  d->inPoint = 0;
  d->outPoint = d->length - delay;
  return d->inputs != nullptr;
}

void line_free(AXFX_REVERB_DELAYLINE* d) {
  release(d->inputs);
  d->inputs = nullptr;  // port: the console leaves the pointer
}

// One comb step: writes x + coef * (last output), reads the delayed value. Returns it.
inline f32 comb_step(AXFX_REVERB_DELAYLINE& c, f32 coef, f32 x) {
  c.inputs[c.inPoint] = madd(coef, c.lastOutput, x);
  if (++c.inPoint == c.length) c.inPoint = 0;
  const f32 out = c.inputs[c.outPoint];
  if (++c.outPoint == c.length) c.outPoint = 0;
  c.lastOutput = out;
  return out;
}

// One all-pass step on input s with coefficient g. Returns the output.
inline f32 allpass_step(AXFX_REVERB_DELAYLINE& a, f32 g, f32 s) {
  const f32 w = madd(g, a.lastOutput, s);
  a.inputs[a.inPoint] = w;
  if (++a.inPoint == a.length) a.inPoint = 0;
  const f32 y = nmsub(g, w, a.lastOutput);
  a.lastOutput = a.inputs[a.outPoint];
  if (++a.outPoint == a.length) a.outPoint = 0;
  return y;
}

bool reverb_params_valid(f32 coloration, f32 time, f32 mix, f32 damping, f32 preDelay) {
  return coloration >= 0.0f && coloration <= 1.0f && time >= 0.01f && time <= 10.0f && mix >= 0.0f && mix <= 1.0f &&
         damping >= 0.0f && damping <= 1.0f && preDelay >= 0.0f && preDelay <= 0.1f;
}

f32 comb_coef(s32 length, f32 time_samples) { return std::pow(10.0f, static_cast<f32>(-3 * length) / time_samples); }

f32 damping_coef(f32 damping) {
  if (damping < 0.05f) damping = 0.05f;
  return 1.0f - (0.05f + 0.8f * damping);
}

// Allocates the three pre-delay lines (none for a pre-delay of 0).
bool predelay_create(f32 preDelay, s32& time, f32** line, f32** ptr) {
  bool ok = true;
  if (preDelay != 0.0f) {
    time = trunc_s32(32000.0f * preDelay);
    for (int k = 0; k < 3; k++) {
      line[k] = alloc_array<f32>(static_cast<u32>(time));
      ptr[k] = line[k];
      ok = ok && line[k] != nullptr;
    }
  } else {
    time = 0;
    for (int k = 0; k < 3; k++) line[k] = ptr[k] = nullptr;
  }
  return ok;
}

void predelay_free(s32 time, f32** line, f32** ptr) {
  if (time == 0) return;
  for (int k = 0; k < 3; k++) {
    release(line[k]);
    line[k] = ptr[k] = nullptr;  // port: the console leaves the pointers
  }
}

// ---- high-quality reverb (ReverbHICreate / HandleReverb / ReverbHIFree) ----

void revhi_free(AXFX_REVHI_WORK* rv) {
  for (AXFX_REVERB_DELAYLINE& d : rv->AP) line_free(&d);
  for (AXFX_REVERB_DELAYLINE& d : rv->C) line_free(&d);
  predelay_free(rv->preDelayTime, rv->preDelayLine, rv->preDelayPtr);
}

bool revhi_create(AXFX_REVHI_WORK* rv, f32 coloration, f32 time, f32 mix, f32 damping, f32 preDelay, f32 crosstalk) {
  if (!reverb_params_valid(coloration, time, mix, damping, preDelay) || crosstalk < 0.0f || crosstalk > 1.0f)
    return false;
  std::memset(rv, 0, sizeof *rv);
  const f32 time_samples = 32000.0f * time;
  bool ok = true;
  for (int k = 0; k < 3; k++) {
    for (int i = 0; i < 3; i++) {
      ok = line_create(&rv->C[3 * k + i], kRevHiComb[i]) && ok;
      rv->combCoef[3 * k + i] = comb_coef(kRevHiComb[i], time_samples);
    }
    for (int i = 0; i < 2; i++) ok = line_create(&rv->AP[3 * k + i], kRevHiAllPass[i]) && ok;
    ok = line_create(&rv->AP[3 * k + 2], kRevHiAllPassLast[k]) && ok;
    rv->lpLastout[k] = 0.0f;
  }
  rv->allPassCoeff = coloration;
  rv->level = mix;
  rv->crosstalk = crosstalk;
  rv->damping = damping_coef(damping);
  ok = predelay_create(preDelay, rv->preDelayTime, rv->preDelayLine, rv->preDelayPtr) && ok;
  if (!ok) revhi_free(rv);  // port: out of memory (the console does not check)
  return ok;
}

// L/R crosstalk before the reverb: l' = l (1 - c/2) + r c/2, r' = l c/2 + r (1 - c/2), rounded.
void revhi_crosstalk(s32* l, s32* r, f32 other, f32 same) {
  for (int n = 0; n < kFrame; n++) {
    const f32 fl = static_cast<f32>(l[n]), fr = static_cast<f32>(r[n]);
    const f32 nl = (fl * same) + (fr * other);  // ps_mul + ps_sum0: single products, single sum
    const f32 nr = (fl * other) + (fr * same);
    l[n] = round_s32(nl);
    r[n] = round_s32(nr);
  }
}

void revhi_channel(s32* samples, AXFX_REVHI_WORK* rv, int k) {
  if (!rv->C[3 * k].inputs) return;  // port: Init failed (the console would crash)
  const f32 g = rv->allPassCoeff, damping = rv->damping;
  const f32 wet = rv->level * 0.6f, dry = 0.6f - wet;
  AXFX_REVERB_DELAYLINE* c = &rv->C[3 * k];
  AXFX_REVERB_DELAYLINE* ap = &rv->AP[3 * k];
  const f32 c0 = rv->combCoef[3 * k], c1 = rv->combCoef[3 * k + 1], c2 = rv->combCoef[3 * k + 2];
  f32 lp = rv->lpLastout[k];
  for (int n = 0; n < kFrame; n++) {
    const f32 in = static_cast<f32>(samples[n]);
    f32 x = in;
    if (rv->preDelayTime != 0) {
      // console quirk (see the top): the pointer never advances, the delay is one sample
      f32* p = rv->preDelayPtr[k];
      x = *p;
      *p = in;
    }
    f32 s = comb_step(c[0], c0, x) + comb_step(c[1], c1, x);
    s = s + comb_step(c[2], c2, x);
    s = allpass_step(ap[0], g, s);
    s = allpass_step(ap[1], g, s);
    s = madd(damping, lp, s * 0.3f);
    lp = s;
    s = allpass_step(ap[2], g, s);
    samples[n] = trunc_s32(madd(wet, s, dry * in));
  }
  rv->lpLastout[k] = lp;
}

// ---- standard reverb (ReverbSTDCreate / HandleReverb / ReverbSTDFree) ----

void revstd_free(AXFX_REVSTD_WORK* rv) {
  for (AXFX_REVERB_DELAYLINE& d : rv->AP) line_free(&d);
  for (AXFX_REVERB_DELAYLINE& d : rv->C) line_free(&d);
  predelay_free(rv->preDelayTime, rv->preDelayLine, rv->preDelayPtr);
}

bool revstd_create(AXFX_REVSTD_WORK* rv, f32 coloration, f32 time, f32 mix, f32 damping, f32 preDelay) {
  if (!reverb_params_valid(coloration, time, mix, damping, preDelay)) return false;
  std::memset(rv, 0, sizeof *rv);
  const f32 time_samples = 32000.0f * time;
  bool ok = true;
  for (int k = 0; k < 3; k++) {
    for (int i = 0; i < 2; i++) {
      ok = line_create(&rv->C[2 * k + i], kRevStdComb[i]) && ok;
      rv->combCoef[2 * k + i] = comb_coef(kRevStdComb[i], time_samples);
    }
    for (int i = 0; i < 2; i++) ok = line_create(&rv->AP[2 * k + i], kRevStdAllPass[i]) && ok;
    rv->lpLastout[k] = 0.0f;
  }
  rv->allPassCoeff = coloration;
  rv->level = mix;
  rv->damping = damping_coef(damping);
  ok = predelay_create(preDelay, rv->preDelayTime, rv->preDelayLine, rv->preDelayPtr) && ok;
  if (!ok) revstd_free(rv);  // port: out of memory (the console does not check)
  return ok;
}

void revstd_channel(s32* samples, AXFX_REVSTD_WORK* rv, int k) {
  if (!rv->C[2 * k].inputs) return;  // port: Init failed (the console would crash)
  const f32 g = rv->allPassCoeff, damping = rv->damping;
  const f32 wet = rv->level * 0.6f, dry = 0.6f - wet;
  AXFX_REVERB_DELAYLINE* c = &rv->C[2 * k];
  AXFX_REVERB_DELAYLINE* ap = &rv->AP[2 * k];
  const f32 c0 = rv->combCoef[2 * k], c1 = rv->combCoef[2 * k + 1];
  f32 lp = rv->lpLastout[k];
  f32* const line = rv->preDelayLine[k];
  f32* p = rv->preDelayPtr[k];
  for (int n = 0; n < kFrame; n++) {
    const f32 in = static_cast<f32>(samples[n]);
    f32 x = in;
    if (rv->preDelayTime != 0) {  // a ring of preDelayTime - 1 entries
      x = *p;
      *p++ = in;
      if (p == line + (rv->preDelayTime - 1)) p = line;
    }
    f32 s = comb_step(c[0], c0, x) + comb_step(c[1], c1, x);
    s = allpass_step(ap[0], g, s);
    s = madd(damping, lp, s * 0.3f);
    lp = s;
    s = allpass_step(ap[1], g, s);
    samples[n] = trunc_s32(madd(wet, s, dry * in));
  }
  rv->lpLastout[k] = lp;
  rv->preDelayPtr[k] = p;
}

// ---- chorus (do_src1 / do_src2) ----

// The coefficient row of a read position: bits 3..0 and 31..29 of the fraction (console quirk, see the
// top; the fraction's low 16 bits are always 0, so this is (posLo >> 29)).
inline const s16* chorus_coef(u32 posLo) {
  const u32 rot = (posLo << 7) | (posLo >> 25);
  return kChorusCoef[(rot & 0x7F0u) >> 4];
}

inline f32 coef_f(s16 c) { return static_cast<f32>(c) * (1.0f / 32768.0f); }

// Step below 1 (pitchHi 0): the window advances by one sample on a carry of the fraction.
void chorus_src1(AXFX_CHORUS_SRCINFO* s) {
  u32 lo = s->posLo, hi = s->posHi;
  f32 f1 = static_cast<f32>(s->old[0]), f2 = static_cast<f32>(s->old[1]), f3 = static_cast<f32>(s->old[2]);
  f32 f4 = static_cast<f32>(s->smpBase[hi]);
  for (int n = 0; n < kFrame; n++) {
    const s16* t = chorus_coef(lo);
    const u32 prev = lo;
    lo += s->pitchLo;
    f32 acc = f1 * coef_f(t[0]);
    acc = madd(f2, coef_f(t[1]), acc);
    acc = madd(f3, coef_f(t[2]), acc);
    acc = madd(f4, coef_f(t[3]), acc);
    if (lo < prev) {  // carry
      f1 = f2;
      f2 = f3;
      f3 = f4;
      if (++hi == s->trigger) hi = s->target;
      if (n < kFrame - 1) f4 = static_cast<f32>(s->smpBase[hi]);
    }
    s->dest[n] = trunc_s32(acc);
  }
  s->old[0] = trunc_s32(f1);
  s->old[1] = trunc_s32(f2);
  s->old[2] = trunc_s32(f3);
  s->posLo = lo;
  s->posHi = hi;
}

// Step of 1 or more (pitchHi 1): the window advances by one sample, by two on a carry.
void chorus_src2(AXFX_CHORUS_SRCINFO* s) {
  u32 lo = s->posLo, hi = s->posHi;
  f32 f1 = static_cast<f32>(s->old[0]), f2 = static_cast<f32>(s->old[1]), f3 = static_cast<f32>(s->old[2]);
  f32 f4 = static_cast<f32>(s->smpBase[hi]);
  for (int n = 0; n < kFrame; n++) {
    const s16* t = chorus_coef(lo);
    const u32 prev = lo;
    lo += s->pitchLo;
    hi++;
    f32 acc = f1 * coef_f(t[0]);
    acc = madd(f2, coef_f(t[1]), acc);
    acc = madd(f3, coef_f(t[2]), acc);
    if (lo >= prev) {  // no carry: one sample
      f1 = f2;
      f2 = f3;
      f3 = f4;
    } else {  // carry: two samples
      if (hi == s->trigger) hi = s->target;
      const s32 a = s->smpBase[hi++];
      f1 = f3;
      f2 = f4;
      f3 = static_cast<f32>(a);
    }
    if (hi == s->trigger) hi = s->target;
    acc = madd(f4, coef_f(t[3]), acc);
    if (n < kFrame - 1) f4 = static_cast<f32>(s->smpBase[hi]);
    s->dest[n] = trunc_s32(acc);
  }
  s->old[0] = trunc_s32(f1);
  s->old[1] = trunc_s32(f2);
  s->old[2] = trunc_s32(f3);
  s->posLo = lo;
  s->posHi = hi;
}

}  // namespace

extern "C" {

void AXFXSetHooks(AXFXAllocFunc alloc, AXFXFreeFunc free) {
  g_alloc = alloc ? alloc : default_alloc;
  g_free = free ? free : default_free;
}

void AXFXGetHooks(AXFXAllocFunc* alloc, AXFXFreeFunc* free) {
  if (alloc) *alloc = g_alloc;
  if (free) *free = g_free;
}

// ---- standard reverb --------------------------------------------------------------------------

BOOL AXFXReverbStdInit(AXFX_REVERBSTD* rev) {
  fzgx::port::audio::trace("AXFX reverb std %p: time %.3f preDelay %.3f damping %.3f coloration %.3f mix %.3f\n",
                           static_cast<void*>(rev), rev->time, rev->preDelay, rev->damping, rev->coloration, rev->mix);
  const BOOL level = OSDisableInterrupts();
  rev->tempDisableFX = 0;
  const bool ok = revstd_create(&rev->rv, rev->coloration, rev->time, rev->mix, rev->damping, rev->preDelay);
  OSRestoreInterrupts(level);
  return ok ? TRUE : FALSE;
}

BOOL AXFXReverbStdShutdown(AXFX_REVERBSTD* rev) {
  const BOOL level = OSDisableInterrupts();
  revstd_free(&rev->rv);
  OSRestoreInterrupts(level);
  return TRUE;
}

BOOL AXFXReverbStdSettings(AXFX_REVERBSTD* rev) {
  AXFXReverbStdShutdown(rev);
  return AXFXReverbStdInit(rev);
}

void AXFXReverbStdCallback(void* data, void* context) {
  auto* rev = static_cast<AXFX_REVERBSTD*>(context);
  auto* b = static_cast<AXFX_BUFFERUPDATE*>(data);
  if (!rev || rev->tempDisableFX) return;
  // the console passes only the left buffer and runs on into the right and surround buffers, which
  // follow it in memory
  revstd_channel(b->left, &rev->rv, 0);
  revstd_channel(b->right, &rev->rv, 1);
  revstd_channel(b->surround, &rev->rv, 2);
}

// ---- high-quality reverb ----------------------------------------------------------------------

BOOL AXFXReverbHiInit(AXFX_REVERBHI* rev) {
  fzgx::port::audio::trace(
      "AXFX reverb hi %p: time %.3f preDelay %.3f damping %.3f coloration %.3f mix %.3f crosstalk %.3f\n",
      static_cast<void*>(rev), rev->time, rev->preDelay, rev->damping, rev->coloration, rev->mix, rev->crosstalk);
  const BOOL level = OSDisableInterrupts();
  rev->tempDisableFX = 0;
  const bool ok =
      revhi_create(&rev->rv, rev->coloration, rev->time, rev->mix, rev->damping, rev->preDelay, rev->crosstalk);
  OSRestoreInterrupts(level);
  return ok ? TRUE : FALSE;
}

BOOL AXFXReverbHiShutdown(AXFX_REVERBHI* rev) {
  const BOOL level = OSDisableInterrupts();
  revhi_free(&rev->rv);
  OSRestoreInterrupts(level);
  return TRUE;
}

BOOL AXFXReverbHiSettings(AXFX_REVERBHI* rev) {
  AXFXReverbHiShutdown(rev);
  return AXFXReverbHiInit(rev);
}

void AXFXReverbHiCallback(void* data, void* context) {
  auto* rev = static_cast<AXFX_REVERBHI*>(context);
  auto* b = static_cast<AXFX_BUFFERUPDATE*>(data);
  if (!rev || rev->tempDisableFX) return;
  if (rev->rv.crosstalk != 0.0f) {
    const f32 other = 0.5f * rev->rv.crosstalk;
    revhi_crosstalk(b->left, b->right, other, 1.0f - other);
  }
  revhi_channel(b->left, &rev->rv, 0);
  revhi_channel(b->right, &rev->rv, 1);
  revhi_channel(b->surround, &rev->rv, 2);
}

// ---- chorus -----------------------------------------------------------------------------------

BOOL AXFXChorusInit(AXFX_CHORUS* c) {
  fzgx::port::audio::trace("AXFX chorus %p: baseDelay %u variation %u period %u\n", static_cast<void*>(c), c->baseDelay,
                           c->variation, c->period);
  const BOOL level = OSDisableInterrupts();
  AXFX_CHORUS_WORK& w = c->work;
  s32* mem = alloc_array<s32>(3 * 3 * kFrame);  // 0x1680 bytes: three frames per channel
  if (!mem) {
    OSRestoreInterrupts(level);
    return FALSE;
  }
  for (int i = 0; i < 3; i++) {
    w.lastLeft[i] = mem + (0 * 3 + i) * kFrame;
    w.lastRight[i] = mem + (1 * 3 + i) * kFrame;
    w.lastSur[i] = mem + (2 * 3 + i) * kFrame;
  }
  w.currentLast = 1;
  for (int i = 0; i < 4; i++) w.oldLeft[i] = w.oldRight[i] = w.oldSur[i] = 0;
  w.src.trigger = 3 * kFrame;
  w.src.target = 0;
  OSRestoreInterrupts(level);
  return AXFXChorusSettings(c);
}

BOOL AXFXChorusShutdown(AXFX_CHORUS* c) {
  const BOOL level = OSDisableInterrupts();
  release(c->work.lastLeft[0]);
  for (int i = 0; i < 3; i++) c->work.lastLeft[i] = c->work.lastRight[i] = c->work.lastSur[i] = nullptr;  // port
  OSRestoreInterrupts(level);
  return TRUE;
}

BOOL AXFXChorusSettings(AXFX_CHORUS* c) {
  const BOOL level = OSDisableInterrupts();
  AXFX_CHORUS_WORK& w = c->work;
  // read position: (baseDelay - 5) ms behind the start of the newest frame
  w.currentPosHi = 0x140u - (c->baseDelay - 5u) * 32u;
  w.currentPosLo = 0;
  w.currentPosHi = (w.currentPosHi + static_cast<u32>((w.currentLast - 1) * kFrame)) % (3u * kFrame);
  w.pitchOffsetPeriod = (c->period / 5u + 1u) & ~1u;
  w.pitchOffsetPeriodCount = w.pitchOffsetPeriod >> 1;
  // port: a period below 5 ms divides by zero on the console (undefined result); 0 here
  w.pitchOffset = w.pitchOffsetPeriod ? static_cast<s32>((c->variation << 16) / (w.pitchOffsetPeriod * 5u)) : 0;
  OSRestoreInterrupts(level);
  return TRUE;
}

void AXFXChorusCallback(void* data, void* context) {
  auto* c = static_cast<AXFX_CHORUS*>(context);
  auto* b = static_cast<AXFX_BUFFERUPDATE*>(data);
  AXFX_CHORUS_WORK& w = c->work;
  if (!w.lastLeft[0]) return;  // port: Init failed (the console would crash)
  const u8 last = static_cast<u8>((w.currentLast + 1) % 3);
  std::memcpy(w.lastLeft[last], b->left, sizeof(s32) * kFrame);
  std::memcpy(w.lastRight[last], b->right, sizeof(s32) * kFrame);
  std::memcpy(w.lastSur[last], b->surround, sizeof(s32) * kFrame);
  w.src.pitchHi = static_cast<u32>((w.pitchOffset >> 16) + 1);
  w.src.pitchLo = (static_cast<u32>(w.pitchOffset) & 0xFFFFu) << 16;
  if (--w.pitchOffsetPeriodCount == 0) {
    w.pitchOffsetPeriodCount = w.pitchOffsetPeriod;
    w.pitchOffset = -w.pitchOffset;
  }
  s32* const bases[3] = {w.lastLeft[0], w.lastRight[0], w.lastSur[0]};
  s32* const dests[3] = {b->left, b->right, b->surround};
  s32* const olds[3] = {w.oldLeft, w.oldRight, w.oldSur};
  for (int ch = 0; ch < 3; ch++) {
    w.src.posHi = w.currentPosHi;
    w.src.posLo = w.currentPosLo;
    w.src.smpBase = bases[ch];
    w.src.dest = dests[ch];
    w.src.old = olds[ch];
    switch (w.src.pitchHi) {
      case 0:
        chorus_src1(&w.src);
        break;
      case 1:
        chorus_src2(&w.src);
        break;
      default:
        break;
    }
  }
  w.currentPosHi = w.src.posHi % (3u * kFrame);
  w.currentPosLo = w.src.posLo;
  w.currentLast = last;
}

// ---- delay ------------------------------------------------------------------------------------

BOOL AXFXDelaySettings(AXFX_DELAY* d) {
  AXFXDelayShutdown(d);
  const BOOL level = OSDisableInterrupts();
  s32** lines[3] = {&d->left, &d->right, &d->sur};
  bool ok = true;
  for (int i = 0; i < 3; i++) {
    d->currentSize[i] = ((d->delay[i] - 5u) * 32u + 159u) / 160u;
    d->currentPos[i] = 0;
    d->currentFeedback[i] = (d->feedback[i] << 7) / 100u;
    d->currentOutput[i] = (d->output[i] << 7) / 100u;
  }
  for (int i = 0; i < 3; i++) {
    *lines[i] = alloc_array<s32>(d->currentSize[i] * kFrame);
    ok = ok && *lines[i] != nullptr;
  }
  OSRestoreInterrupts(level);
  if (!ok) AXFXDelayShutdown(d);  // port: out of memory (the console does not check)
  return ok ? TRUE : FALSE;
}

BOOL AXFXDelayInit(AXFX_DELAY* d) {
  fzgx::port::audio::trace("AXFX delay %p: delay %u %u %u feedback %u %u %u output %u %u %u\n", static_cast<void*>(d),
                           d->delay[0], d->delay[1], d->delay[2], d->feedback[0], d->feedback[1], d->feedback[2],
                           d->output[0], d->output[1], d->output[2]);
  const BOOL level = OSDisableInterrupts();
  d->left = d->right = d->sur = nullptr;
  OSRestoreInterrupts(level);
  return AXFXDelaySettings(d);
}

BOOL AXFXDelayShutdown(AXFX_DELAY* d) {
  const BOOL level = OSDisableInterrupts();
  release(d->left);
  release(d->right);
  release(d->sur);
  d->left = d->right = d->sur = nullptr;  // port: the console leaves the pointers
  OSRestoreInterrupts(level);
  return TRUE;
}

void AXFXDelayCallback(void* data, void* context) {
  auto* d = static_cast<AXFX_DELAY*>(context);
  auto* b = static_cast<AXFX_BUFFERUPDATE*>(data);
  s32* lines[3] = {d->left, d->right, d->sur};
  s32* bufs[3] = {b->left, b->right, b->surround};
  // mullw (low 32 bits of the product), an arithmetic shift and a wrapping add, like the console
  auto scale = [](s32 x, u32 factor) { return static_cast<s32>(static_cast<u32>(x) * factor) >> 7; };
  for (int ch = 0; ch < 3; ch++) {
    if (!lines[ch] || d->currentSize[ch] == 0) continue;  // port: Init failed / a delay below 5 ms
    s32* line = lines[ch] + d->currentPos[ch] * kFrame;
    const u32 fb = d->currentFeedback[ch], out = d->currentOutput[ch];
    for (int n = 0; n < kFrame; n++) {
      const s32 delayed = line[n];
      line[n] = static_cast<s32>(static_cast<u32>(bufs[ch][n]) + static_cast<u32>(scale(delayed, fb)));
      bufs[ch][n] = scale(delayed, out);
    }
    d->currentPos[ch] = (d->currentPos[ch] + 1) % d->currentSize[ch];
  }
}

}  // extern "C"
