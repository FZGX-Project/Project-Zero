// ADX and AHX decoding (see cri_codec.h).
#include "cri_codec.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fzgx::port::cri {
namespace {

constexpr double kPi = 3.14159265358979323846;

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
uint32_t be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}
int16_t clamp16(int32_t v) { return static_cast<int16_t>(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

}  // namespace

// ---- header -------------------------------------------------------------------------------------

bool parse_header(const uint8_t* p, size_t n, StreamHeader& h) {
  if (n < 0x14 || p[0] != 0x80 || p[1] != 0x00) return false;
  h = StreamHeader{};
  h.data_offset = static_cast<uint32_t>(be16(p + 2)) + 4;
  h.encoding = p[4];
  h.block_size = p[5];
  h.bits = p[6];
  h.channels = p[7];
  h.rate = be32(p + 8);
  h.total_samples = be32(p + 0xC);
  h.highpass = be16(p + 0x10);
  h.version = p[0x12];
  h.flags = p[0x13];
  if (h.channels < 1 || h.channels > 8 || h.rate == 0) return false;
  if (h.encoding == 0x10 || h.encoding == 0x11) {
    h.codec = Codec::kAhx;
    return h.channels == 1;
  }
  if (h.encoding != 3 || h.block_size != 18 || h.bits != 4 || h.flags >= 8) return false;
  h.codec = Codec::kAdx;
  // loop points: version 3 at 0x18, version 4 at 0x24 (flag, start sample, start byte, end sample, end byte)
  const uint32_t loop_at = h.version == 4 ? 0x24 : 0x18;
  if (h.data_offset >= loop_at + 0x14 && n >= loop_at + 0x14 && be32(p + loop_at) != 0) {
    h.loop_start = be32(p + loop_at + 4);
    h.loop_end = be32(p + loop_at + 0xC);
    h.loop = h.loop_end > h.loop_start && h.loop_end <= h.total_samples;
  }
  return true;
}

// ---- ADX ----------------------------------------------------------------------------------------

void AdxDecoder::reset(const StreamHeader& h) {
  channels_ = h.channels;
  block_ = h.block_size;
  // fixed second-order predictor derived from the encoder's high-pass cut-off
  const double a = std::sqrt(2.0) - std::cos(2.0 * kPi * h.highpass / h.rate);
  const double b = std::sqrt(2.0) - 1.0;
  const double c = (a - std::sqrt((a + b) * (a - b))) / b;
  coef1_ = static_cast<int32_t>(c * 8192.0);
  coef2_ = static_cast<int32_t>(c * c * -4096.0);
  std::memset(hist1_, 0, sizeof hist1_);
  std::memset(hist2_, 0, sizeof hist2_);
}

bool AdxDecoder::decode_group(const uint8_t* p, int16_t* out) {
  for (int ch = 0; ch < channels_; ch++) {
    const uint8_t* blk = p + ch * block_;
    const uint16_t scale = be16(blk);
    if (scale & 0x8000) return false;  // end-of-stream marker block
    int32_t h1 = hist1_[ch], h2 = hist2_[ch];
    for (int i = 0; i < kSamplesPerBlock; i++) {
      const uint8_t byte = blk[2 + i / 2];
      int nib = (i & 1) ? (byte & 0xF) : (byte >> 4);
      if (nib & 8) nib -= 16;
      const int32_t s = clamp16(nib * static_cast<int32_t>(scale) + ((coef1_ * h1 + coef2_ * h2) >> 12));
      h2 = h1;
      h1 = s;
      out[i * channels_ + ch] = static_cast<int16_t>(s);
    }
    hist1_[ch] = h1;
    hist2_[ch] = h2;
  }
  return true;
}

// ---- AHX: MPEG-2 (LSF) Layer II -------------------------------------------------------------------

namespace {

// LSF Layer II allocation (ISO 13818-3): 30 subbands; bits of the allocation field and the
// quantizer (number of levels) each allocation value selects.
constexpr int kSbLimit = 30;
constexpr int kNbal[kSbLimit] = {4, 4, 4, 4, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
constexpr int kLevels4[16] = {0, 3, 5, 7, 9, 15, 31, 63, 127, 255, 511, 1023, 2047, 4095, 8191, 16383};
constexpr int kLevels3[8] = {0, 3, 5, 9, 15, 31, 63, 127};
constexpr int kLevels2[4] = {0, 3, 5, 9};

int levels_for(int sb, int alloc) {
  switch (kNbal[sb]) {
    case 4: return kLevels4[alloc];
    case 3: return kLevels3[alloc];
    default: return kLevels2[alloc];
  }
}

class BitReader {
 public:
  BitReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
  uint32_t read(int bits) {
    uint32_t v = 0;
    for (int i = 0; i < bits; i++) {
      const size_t byte = pos_ >> 3;
      uint32_t bit = 0;
      if (byte < n_)
        bit = (p_[byte] >> (7 - (pos_ & 7))) & 1;
      else
        overrun_ = true;
      v = (v << 1) | bit;
      pos_++;
    }
    return v;
  }
  size_t bytes_used() const { return (pos_ + 7) >> 3; }
  bool overrun() const { return overrun_; }

 private:
  const uint8_t* p_;
  size_t n_;
  size_t pos_ = 0;
  bool overrun_ = false;
};

// Filter bank: our own near-perfect-reconstruction pseudo-QMF prototype (511 taps centred on 256,
// cosine-shaped power-complementary response with its -3 dB point at pi/64, Kaiser window; about
// 55 dB reconstruction with its own analysis), used with the MPEG audio cosine modulation (analysis
// phase t - 16, synthesis phase t + 16). The standard prototype is sharper, so decoding real
// streams has a small ripple near the subband edges.
struct FilterBank {
  float proto[512];
  float synth[512][32];     // 32 * proto[t] * cos((16 + t)(2k + 1) pi / 64)
  float analysis[512][32];  // proto[t] * cos((2k + 1)(t - 16) pi / 64)
  FilterBank() {
    // widest power-complementary transition (0 .. pi/32): the best reconstruction at 512 taps
    const double w1 = 0.0, w2 = kPi / 32.0, beta = 4.0;
    auto i0 = [](double x) {
      double sum = 1, term = 1;
      for (int k = 1; k < 40; k++) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
      }
      return sum;
    };
    double total = 0;
    proto[0] = 0.0f;
    std::vector<double> h(512, 0.0);
    for (int t = 1; t < 512; t++) {
      const double n = t - 256;
      // (1/pi) * integral over 0..pi of H(w) cos(w n): flat part analytically, transition numerically
      double flat = n == 0 ? 2.0 * w1 : 2.0 * std::sin(w1 * n) / n;
      double trans = 0;
      constexpr int kSteps = 512;
      const double dw = (w2 - w1) / kSteps;
      for (int s = 0; s < kSteps; s++) {
        const double w = w1 + (s + 0.5) * dw;
        trans += 2.0 * std::cos(0.5 * kPi * (w - w1) / (w2 - w1)) * std::cos(w * n) * dw;
      }
      const double r = n / 256.0;
      const double win = i0(beta * std::sqrt(std::fmax(0.0, 1.0 - r * r))) / i0(beta);
      h[t] = (flat + trans) / kPi * win;
      total += h[t];
    }
    for (int t = 0; t < 512; t++) proto[t] = static_cast<float>(h[t] * 2.0 / total);
    for (int t = 0; t < 512; t++)
      for (int k = 0; k < 32; k++) {
        synth[t][k] = static_cast<float>(32.0 * proto[t] * std::cos((16.0 + t) * (2 * k + 1) * kPi / 64.0));
        analysis[t][k] = static_cast<float>(proto[t] * std::cos((2 * k + 1) * (t - 16.0) * kPi / 64.0));
      }
  }
};

const FilterBank& bank() {
  static const FilterBank b;
  return b;
}

}  // namespace

AhxDecoder::AhxDecoder() { reset(); }

void AhxDecoder::reset() {
  std::memset(hist_, 0, sizeof hist_);
  std::memset(ahist_, 0, sizeof ahist_);
  hist_pos_ = 0;
}

void AhxDecoder::synthesize(const float subbands[32], float pcm[32]) {
  const FilterBank& fb = bank();
  hist_pos_ = (hist_pos_ + 15) & 15;  // newest slot
  std::memcpy(hist_[hist_pos_], subbands, sizeof hist_[0]);
  for (int j = 0; j < 32; j++) {
    float acc = 0.0f;
    for (int h = 0; h < 16; h++) {
      const float* s = hist_[(hist_pos_ + h) & 15];
      const float* g = fb.synth[32 * h + j];
      for (int k = 0; k < 32; k++) acc += g[k] * s[k];
    }
    pcm[j] = acc;
  }
}

void AhxDecoder::analyze(const float pcm[32], float subbands[32]) {
  const FilterBank& fb = bank();
  std::memmove(ahist_ + 32, ahist_, sizeof(float) * (512 - 32));
  for (int i = 0; i < 32; i++) ahist_[i] = pcm[31 - i];  // ahist_[0] = newest
  for (int k = 0; k < 32; k++) {
    float acc = 0.0f;
    for (int t = 0; t < 512; t++) acc += fb.analysis[t][k] * ahist_[t];
    subbands[k] = acc;
  }
}

size_t AhxDecoder::find_sync(const uint8_t* p, size_t n) {
  for (size_t i = 0; i + 4 <= n; i++)
    if (p[i] == 0xFF && (p[i + 1] & 0xF6) == 0xF4 && (p[i + 3] & 0xC0) == 0xC0) return i;
  return n;
}

bool AhxDecoder::decode_frame(const uint8_t* p, size_t n, size_t& consumed, int16_t out[1152]) {
  consumed = 0;
  // header: sync (12 bits), ID 0 = MPEG-2 LSF, layer 2 (bits 10), protection, ..., mode 3 = mono
  if (n < 4 || p[0] != 0xFF || (p[1] & 0xF0) != 0xF0) return false;
  const int id = (p[1] >> 3) & 1, layer = (p[1] >> 1) & 3, protection = p[1] & 1;
  if (id != 0 || layer != 2 || (p[3] >> 6) != 3) return false;
  BitReader br(p, n);
  br.read(32);
  if (!protection) br.read(16);  // CRC

  int alloc[kSbLimit], scfsi[kSbLimit] = {}, scf[kSbLimit][3] = {};
  for (int sb = 0; sb < kSbLimit; sb++) alloc[sb] = static_cast<int>(br.read(kNbal[sb]));
  for (int sb = 0; sb < kSbLimit; sb++)
    if (alloc[sb]) scfsi[sb] = static_cast<int>(br.read(2));
  for (int sb = 0; sb < kSbLimit; sb++) {
    if (!alloc[sb]) continue;
    switch (scfsi[sb]) {
      case 0:
        for (int i = 0; i < 3; i++) scf[sb][i] = static_cast<int>(br.read(6));
        break;
      case 1:
        scf[sb][0] = scf[sb][1] = static_cast<int>(br.read(6));
        scf[sb][2] = static_cast<int>(br.read(6));
        break;
      case 2: scf[sb][0] = scf[sb][1] = scf[sb][2] = static_cast<int>(br.read(6)); break;
      default:
        scf[sb][0] = static_cast<int>(br.read(6));
        scf[sb][1] = scf[sb][2] = static_cast<int>(br.read(6));
        break;
    }
  }
  static const struct ScaleTable {
    float v[64];
    ScaleTable() {
      for (int i = 0; i < 63; i++) v[i] = static_cast<float>(std::pow(2.0, 1.0 - i / 3.0));
      v[63] = 0.0f;
    }
  } scale;

  int16_t* o = out;
  for (int gr = 0; gr < 12; gr++) {
    float sbs[3][32] = {};
    for (int sb = 0; sb < kSbLimit; sb++) {
      if (!alloc[sb]) continue;
      const int L = levels_for(sb, alloc[sb]);
      int v[3];
      if (L == 3 || L == 5 || L == 9) {  // grouped: one codeword for three samples
        uint32_t c = br.read(L == 3 ? 5 : L == 5 ? 7 : 10);
        for (int i = 0; i < 3; i++) {
          v[i] = static_cast<int>(c % static_cast<uint32_t>(L));
          c /= static_cast<uint32_t>(L);
        }
      } else {
        int bits = 0;
        while ((1 << bits) - 1 < L) bits++;
        for (int i = 0; i < 3; i++) v[i] = static_cast<int>(br.read(bits));
      }
      const float f = scale.v[scf[sb][gr / 4]];
      for (int i = 0; i < 3; i++) sbs[i][sb] = static_cast<float>(2 * v[i] - (L - 1)) / static_cast<float>(L) * f;
    }
    for (int i = 0; i < 3; i++) {
      float pcm[32];
      synthesize(sbs[i], pcm);
      for (int j = 0; j < 32; j++) *o++ = clamp16(static_cast<int32_t>(std::lrintf(pcm[j] * 32768.0f)));
    }
  }
  if (br.overrun()) return false;
  consumed = br.bytes_used();
  return true;
}

// ---- whole files ----------------------------------------------------------------------------------

bool decode_file(const std::vector<uint8_t>& file, StreamHeader& h, std::vector<int16_t>& pcm) {
  if (!parse_header(file.data(), file.size(), h)) return false;
  pcm.clear();
  pcm.reserve(static_cast<size_t>(h.total_samples) * h.channels);
  const size_t want = static_cast<size_t>(h.total_samples) * h.channels;
  size_t pos = h.data_offset;
  if (h.codec == Codec::kAdx) {
    AdxDecoder dec;
    dec.reset(h);
    int16_t buf[AdxDecoder::kSamplesPerBlock * 8];
    while (pcm.size() < want && pos + dec.group_bytes() <= file.size()) {
      if (!dec.decode_group(file.data() + pos, buf)) break;
      pos += dec.group_bytes();
      pcm.insert(pcm.end(), buf, buf + AdxDecoder::kSamplesPerBlock * h.channels);
    }
  } else {
    AhxDecoder dec;
    int16_t buf[AhxDecoder::kSamplesPerFrame];
    while (pcm.size() < want && pos < file.size()) {
      const size_t skip = AhxDecoder::find_sync(file.data() + pos, std::min<size_t>(file.size() - pos, 4096));
      if (skip == std::min<size_t>(file.size() - pos, 4096)) break;
      pos += skip;
      size_t used = 0;
      if (!dec.decode_frame(file.data() + pos, file.size() - pos, used, buf)) break;
      pos += used;
      pcm.insert(pcm.end(), buf, buf + AhxDecoder::kSamplesPerFrame);
    }
  }
  if (pcm.size() > want) pcm.resize(want);
  return true;
}

}  // namespace fzgx::port::cri
