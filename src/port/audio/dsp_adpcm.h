// DSP-ADPCM (the console's 4-bit sample format) and small sample helpers shared by the mixer,
// the tests and the tools. Frames are 8 bytes: one header byte (predictor index << 4 | scale
// exponent) and 14 four-bit samples; sample addresses count nibbles, so nibbles 0 and 1 of every
// 16-nibble frame are the header.
#pragma once

#include <cstddef>
#include <cstdint>

namespace fzgx::port::audio {

inline int16_t clamp16(int32_t v) { return static_cast<int16_t>(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

// Decodes one nibble with the frame's header `pred_scale`, the 8 coefficient pairs (signed 4.11)
// and the two previous outputs (updated).
inline int16_t dsp_adpcm_sample(int nibble, uint16_t pred_scale, const int16_t coefs[16], int16_t& yn1,
                                int16_t& yn2) {
  const int s = (nibble & 8) ? (nibble & 0xF) - 16 : (nibble & 0xF);
  const int idx = (pred_scale >> 4) & 7;
  const int32_t c1 = coefs[idx * 2], c2 = coefs[idx * 2 + 1];
  const int32_t scale = 1 << (pred_scale & 0xF);
  const int32_t v = ((s * scale) << 11) + 0x400 + c1 * yn1 + c2 * yn2;
  const int16_t out = clamp16(v >> 11);
  yn2 = yn1;
  yn1 = out;
  return out;
}

// Decodes `nsamples` samples of a DSP-ADPCM stream that starts at a frame boundary.
inline void dsp_adpcm_decode(const uint8_t* src, size_t nsamples, const int16_t coefs[16], int16_t* out,
                             int16_t yn1 = 0, int16_t yn2 = 0) {
  size_t n = 0;
  for (size_t frame = 0; n < nsamples; frame++) {
    const uint8_t* f = src + frame * 8;
    const uint16_t ps = f[0];
    for (int i = 0; i < 14 && n < nsamples; i++, n++) {
      const uint8_t b = f[1 + i / 2];
      out[n] = dsp_adpcm_sample((i & 1) ? (b & 0xF) : (b >> 4), ps, coefs, yn1, yn2);
    }
  }
}

// Nibble address of the n-th sample of a DSP-ADPCM stream whose first frame starts at nibble `base`.
inline uint32_t dsp_adpcm_nibble_address(uint32_t base, uint32_t n) { return base + (n / 14) * 16 + 2 + n % 14; }

}  // namespace fzgx::port::audio
