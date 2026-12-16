// Native replacement of main.dol's JPEG decoder library (see include/jpeg/jpeg.h): baseline sequential
// Huffman JPEG with three interleaved components, restart intervals, output into a GX_TF_RGBA8 texture.
#include "jpeg/jpeg.h"

#include <cmath>
#include <cstring>

namespace {

struct HuffTable {
  u8 present;
  u8 vals[256];
  s32 mincode[17];
  s32 maxcode[18];  // [17] = sentinel
  s32 valptr[17];
};

struct Component {
  u8 id;
  u8 h, v;    // sampling factors (1..2)
  u8 tq;      // quantization table
  u8 td, ta;  // Huffman tables of the scan
  s32 dc_pred;
};

// The decoder state, kept in the caller's work memory.
struct State {
  float quant[4][64];  // in zig-zag order
  u8 quant_present[4];
  HuffTable dc[4];
  HuffTable ac[4];
  Component comp[3];
  u8 comp_num;
  u8 scan_order[3];  // frame component index of each scan component
  u8 hmax, vmax;
  u16 width, height;
  u16 restart_interval;
  const u8* scan;  // first byte of the entropy-coded data
};
static_assert(sizeof(State) <= JPEG_WORK_SIZE, "JPEG state must fit the work memory the console library asks for");

// Natural (row-major) index of each zig-zag position.
constexpr u8 kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                            41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                            30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

// Colour conversion factors of the console library (.sdata2 0x801A71A8..0x801A71B4).
constexpr float kCrToR = 1.40260005f;
constexpr float kCrToG = -0.714139998f;
constexpr float kCbToG = -0.344139993f;
constexpr float kCbToB = 1.77199996f;

u16 read_be16(const u8* p) { return static_cast<u16>((p[0] << 8) | p[1]); }

// psq_st of a float into an unsigned byte: clamped, then truncated.
u8 store_u8(float f) {
  if (!(f > 0.0f)) return 0;
  if (f >= 255.0f) return 255;
  return static_cast<u8>(f);
}

// ---- table and header segments (p points at the segment length) ----

int read_dqt(State& s, const u8* p) {
  const u32 len = read_be16(p);
  if (len < 2) return JPEG_ERROR_BAD_TABLE;
  const u8* end = p + len;
  p += 2;
  while (p < end) {
    const u32 pq = *p >> 4, tq = *p & 0xF;
    p++;
    if (tq >= 4 || pq > 1) return JPEG_ERROR_BAD_TABLE;
    for (int k = 0; k < 64; k++) {
      if (pq == 0) {
        s.quant[tq][k] = static_cast<float>(*p++);
      } else {
        s.quant[tq][k] = static_cast<float>(read_be16(p));
        p += 2;
      }
    }
    s.quant_present[tq] = 1;
  }
  return p == end ? JPEG_ERROR_NONE : JPEG_ERROR_BAD_TABLE;
}

int read_dht(State& s, const u8* p) {
  const u32 len = read_be16(p);
  if (len < 2) return JPEG_ERROR_BAD_TABLE;
  const u8* end = p + len;
  p += 2;
  while (p < end) {
    const u32 tc = *p >> 4, th = *p & 0xF;
    p++;
    if (tc > 1 || th >= 4) return JPEG_ERROR_BAD_TABLE;
    HuffTable& t = tc == 0 ? s.dc[th] : s.ac[th];
    const u8* counts = p;
    p += 16;
    u32 total = 0;
    for (int l = 0; l < 16; l++) total += counts[l];
    if (total > 256) return JPEG_ERROR_BAD_TABLE;
    std::memcpy(t.vals, p, total);
    p += total;
    // Canonical codes: codes of each length are consecutive, starting where the previous length ended.
    s32 code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
      t.valptr[l] = k;
      t.mincode[l] = code;
      code += counts[l - 1];
      k += counts[l - 1];
      t.maxcode[l] = counts[l - 1] ? code - 1 : -1;
      code <<= 1;
    }
    t.maxcode[17] = 0x7FFFFFFF;
    t.present = 1;
  }
  return p == end ? JPEG_ERROR_NONE : JPEG_ERROR_BAD_TABLE;
}

int read_sof0(State& s, const u8* p) {
  const u32 len = read_be16(p);
  if (len < 8 || p[2] != 8) return JPEG_ERROR_BAD_TABLE;
  s.height = read_be16(p + 3);
  s.width = read_be16(p + 5);
  s.comp_num = p[7];
  if (s.comp_num != 3 || len != 8u + 3u * s.comp_num) return JPEG_ERROR_BAD_TABLE;
  s.hmax = s.vmax = 1;
  for (int i = 0; i < s.comp_num; i++) {
    Component& c = s.comp[i];
    c.id = p[8 + i * 3];
    c.h = p[9 + i * 3] >> 4;
    c.v = p[9 + i * 3] & 0xF;
    c.tq = p[10 + i * 3];
    if (c.h < 1 || c.h > 2 || c.v < 1 || c.v > 2 || c.tq >= 4) return JPEG_ERROR_BAD_TABLE;
    if (c.h > s.hmax) s.hmax = c.h;
    if (c.v > s.vmax) s.vmax = c.v;
  }
  return JPEG_ERROR_NONE;
}

int read_sos(State& s, const u8* p) {
  const u32 len = read_be16(p);
  const u32 ns = p[2];
  if (s.comp_num == 0 || ns != s.comp_num || len != 6u + 2u * ns) return JPEG_ERROR_BAD_TABLE;
  for (u32 i = 0; i < ns; i++) {
    const u8 id = p[3 + i * 2], tables = p[4 + i * 2];
    int found = -1;
    for (int c = 0; c < s.comp_num; c++) {
      if (s.comp[c].id == id) found = c;
    }
    if (found < 0) return JPEG_ERROR_BAD_TABLE;
    Component& c = s.comp[found];
    c.td = tables >> 4;
    c.ta = tables & 0xF;
    if (c.td >= 4 || c.ta >= 4 || !s.dc[c.td].present || !s.ac[c.ta].present || !s.quant_present[c.tq]) {
      return JPEG_ERROR_BAD_TABLE;
    }
    s.scan_order[i] = static_cast<u8>(found);
  }
  s.scan = p + len;
  return JPEG_ERROR_NONE;
}

// ---- entropy-coded data ----

struct BitReader {
  const u8* p;
  u32 buf;  // MSB-aligned
  int bits;
  bool marker;  // reached a marker: the rest reads as zero bits
};

void fill(BitReader& r) {
  while (r.bits <= 24) {
    u32 b = 0;
    if (!r.marker) {
      b = r.p[0];
      if (b == 0xFF) {
        if (r.p[1] == 0x00) {
          r.p += 2;  // stuffed zero byte
        } else {
          r.marker = true;
          b = 0;
        }
      } else {
        r.p++;
      }
    }
    r.buf |= b << (24 - r.bits);
    r.bits += 8;
  }
}

u32 get_bits(BitReader& r, int n) {
  if (n == 0) return 0;
  fill(r);
  const u32 v = r.buf >> (32 - n);
  r.buf <<= n;
  r.bits -= n;
  return v;
}

s32 extend(u32 v, int n) {
  return n == 0 ? 0 : (v < (1u << (n - 1)) ? static_cast<s32>(v) - (1 << n) + 1 : static_cast<s32>(v));
}

int decode_huff(BitReader& r, const HuffTable& t) {
  fill(r);
  s32 code = 0;
  for (int l = 1; l <= 16; l++) {
    code = (code << 1) | static_cast<s32>(r.buf >> 31);
    r.buf <<= 1;
    r.bits--;
    if (code <= t.maxcode[l]) return t.vals[t.valptr[l] + code - t.mincode[l]];
  }
  return -1;
}

void restart(BitReader& r, State& s) {
  r.buf = 0;
  r.bits = 0;
  if (r.p[0] == 0xFF && r.p[1] >= 0xD0 && r.p[1] <= 0xD7) r.p += 2;
  r.marker = false;
  for (int c = 0; c < s.comp_num; c++) s.comp[c].dc_pred = 0;
}

// cos table of the inverse DCT: [x][u] = C(u)/2 * cos((2x+1)u*pi/16)
float g_idct_cos[8][8];
bool g_idct_ready = false;

void idct_init() {
  if (g_idct_ready) return;
  const double pi = 3.14159265358979323846;
  for (int x = 0; x < 8; x++) {
    for (int u = 0; u < 8; u++) {
      const double cu = u == 0 ? std::sqrt(0.5) : 1.0;
      g_idct_cos[x][u] = static_cast<float>(cu * 0.5 * std::cos((2 * x + 1) * u * pi / 16.0));
    }
  }
  g_idct_ready = true;
}

// Decodes one 8x8 block into `out` (row stride `stride`). False on corrupt data.
bool decode_block(BitReader& r, State& s, Component& c, u8* out, int stride) {
  float coef[64] = {};
  const float* q = s.quant[c.tq];
  int t = decode_huff(r, s.dc[c.td]);
  if (t < 0 || t > 11) return false;
  c.dc_pred += extend(get_bits(r, t), t);
  coef[0] = static_cast<float>(c.dc_pred) * q[0];
  for (int k = 1; k < 64;) {
    const int rs = decode_huff(r, s.ac[c.ta]);
    if (rs < 0) return false;
    const int run = rs >> 4, size = rs & 0xF;
    if (size == 0) {
      if (run != 15) break;  // end of block
      k += 16;
      continue;
    }
    k += run;
    if (k > 63) return false;
    coef[kZigzag[k]] = static_cast<float>(extend(get_bits(r, size), size)) * q[k];
    k++;
  }
  float rows[64];
  for (int v = 0; v < 8; v++) {
    for (int x = 0; x < 8; x++) {
      float sum = 0.0f;
      for (int u = 0; u < 8; u++) sum += coef[v * 8 + u] * g_idct_cos[x][u];
      rows[v * 8 + x] = sum;
    }
  }
  for (int y = 0; y < 8; y++) {
    for (int x = 0; x < 8; x++) {
      float sum = 0.0f;
      for (int v = 0; v < 8; v++) sum += rows[v * 8 + x] * g_idct_cos[y][v];
      out[y * stride + x] = store_u8(std::floor(sum + 128.5f));
    }
  }
  return true;
}

State* state_of(JPEGDecoder* decoder) { return static_cast<State*>(decoder->work); }

}  // namespace

extern "C" BOOL JPEGGetInfo(const void* jpeg, JPEGInfo* info) {
  const u8* p = static_cast<const u8*>(jpeg);
  u8 h[3] = {}, v[3] = {};

  std::memset(info, 0, sizeof(*info));
  if (p[0] != 0xFF || p[1] != 0xD8) return FALSE;
  p += 2;
  for (;;) {
    if (*p++ != 0xFF) return FALSE;
    while (*p == 0xFF) p++;
    const u8 marker = *p++;
    if (marker == 0xC0) {
      info->height = read_be16(p + 3);
      info->width = read_be16(p + 5);
      if (p[7] != 3) return FALSE;
      for (int i = 0; i < 3; i++) {
        h[i] = p[9 + i * 3] >> 4;
        v[i] = p[9 + i * 3] & 0xF;
      }
      break;
    }
    if (marker < 0xC0) return FALSE;
    p += read_be16(p);  // skip the segment
  }
  // port: the console divides without checking for zero factors (undefined result on the CPU)
  auto ratio = [](u8 a, u8 b) { return b != 0 ? a / b : -1; };
  if (ratio(h[0], h[1]) == 2 && ratio(h[0], h[2]) == 2) {
    if (ratio(v[0], v[1]) == 2 && ratio(v[0], v[2]) == 2) {
      info->kind = JPEG_KIND_420;
    } else if (v[0] == v[1] && v[0] == v[2]) {
      info->kind = JPEG_KIND_422;
    }
  } else if (h[0] == h[1] && h[0] == h[2]) {
    if (v[0] == v[1] && v[0] == v[2]) info->kind = JPEG_KIND_444;
  } else {
    return FALSE;
  }
  return TRUE;
}

extern "C" BOOL JPEGDecoderInit(JPEGDecoder* decoder, u8* error, void* work, const void* jpeg, const JPEGInfo* info) {
  u32 misaligned = 0;
  switch (info->kind) {
    case JPEG_KIND_444:
      misaligned = (info->width & 7) | (info->height & 7);
      break;
    case JPEG_KIND_422:
      misaligned = (info->width & 0xF) | (info->height & 7);
      break;
    case JPEG_KIND_420:
      misaligned = (info->width & 0xF) | (info->height & 0xF);
      break;
    default:
      break;
  }
  if (misaligned != 0 || info->width > 0x400 || info->height > 0x400) {
    *error = JPEG_ERROR_BAD_SIZE;
    return FALSE;
  }
  decoder->jpeg = static_cast<const u8*>(jpeg);
  decoder->work = work;
  if (work == nullptr) {
    *error = JPEG_ERROR_NO_WORK;
    return FALSE;
  }
  State& s = *static_cast<State*>(work);
  std::memset(&s, 0, sizeof(s));

  const u8* p = decoder->jpeg;
  for (;;) {
    if (*p++ != 0xFF) {
      *error = JPEG_ERROR_NO_MARKER;
      return FALSE;
    }
    while (*p == 0xFF) p++;
    const u8 marker = *p++;
    int err = JPEG_ERROR_NONE;
    switch (marker) {
      case 0xC0:
        err = read_sof0(s, p);
        break;
      case 0xC4:
        err = read_dht(s, p);
        break;
      case 0xDB:
        err = read_dqt(s, p);
        break;
      case 0xD8:
        continue;  // SOI: no segment
      case 0xDD:   // DRI
        s.restart_interval = read_be16(p + 2);
        break;
      case 0xDA:
        err = read_sos(s, p);
        if (err == JPEG_ERROR_NONE) {
          *error = JPEG_ERROR_NONE;
          return TRUE;
        }
        break;
      default:
        if ((marker >= 0xE0 && marker <= 0xEF) || marker == 0xFE) break;  // APPn, COM: skipped
        *error = JPEG_ERROR_MARKER;
        return FALSE;
    }
    if (err != JPEG_ERROR_NONE) {
      *error = static_cast<u8>(err);
      return FALSE;
    }
    p += read_be16(p);
  }
}

extern "C" void JPEGDecodeRGBA8(JPEGDecoder* decoder, void* texture, u8 alpha) {
  State& s = *state_of(decoder);
  u8* out = static_cast<u8*>(texture);
  const int width = s.width, height = s.height;
  const int mcu_w = 8 * s.hmax, mcu_h = 8 * s.vmax;
  const int mcus_x = (width + mcu_w - 1) / mcu_w, mcus_y = (height + mcu_h - 1) / mcu_h;
  const int tiles_x = (width + 3) / 4;
  u8 planes[3][16 * 16];
  BitReader r = {s.scan, 0, 0, false};

  idct_init();
  for (int c = 0; c < s.comp_num; c++) s.comp[c].dc_pred = 0;
  int mcu = 0;
  for (int my = 0; my < mcus_y; my++) {
    for (int mx = 0; mx < mcus_x; mx++, mcu++) {
      if (s.restart_interval != 0 && mcu != 0 && mcu % s.restart_interval == 0) restart(r, s);
      for (int i = 0; i < s.comp_num; i++) {
        Component& c = s.comp[s.scan_order[i]];
        u8* plane = planes[s.scan_order[i]];
        for (int bv = 0; bv < c.v; bv++) {
          for (int bh = 0; bh < c.h; bh++) {
            if (!decode_block(r, s, c, plane + bv * 8 * 16 + bh * 8, 16)) return;  // corrupt data
          }
        }
      }
      // Colour conversion of the MCU into the 4x4 tiles of the texture (the console converts four pixels at
      // a time, nearest chroma sample, no interpolation).
      for (int py = 0; py < mcu_h; py++) {
        const int y = my * mcu_h + py;
        if (y >= height) break;
        const u8* yrow = planes[0] + py * 16;
        const u8* urow = planes[1] + (py * s.comp[1].v / s.vmax) * 16;
        const u8* vrow = planes[2] + (py * s.comp[2].v / s.vmax) * 16;
        for (int px = 0; px < mcu_w; px++) {
          const int x = mx * mcu_w + px;
          if (x >= width) break;
          const float lum = yrow[px];
          const float cb = urow[px * s.comp[1].h / s.hmax] - 128.0f;
          const float cr = vrow[px * s.comp[2].h / s.hmax] - 128.0f;
          u8* tile = out + ((y >> 2) * tiles_x + (x >> 2)) * 64;
          const int idx = ((y & 3) * 4 + (x & 3)) * 2;
          tile[idx] = alpha;
          tile[idx + 1] = store_u8(cr * kCrToR + lum);
          tile[32 + idx] = store_u8(cb * kCbToG + (cr * kCrToG + lum));
          tile[32 + idx + 1] = store_u8(cb * kCbToB + lum);
        }
      }
    }
  }
}
