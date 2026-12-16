// GX texel formats -> RGBA8. The layouts and bit expansions follow the documented hardware
// behaviour (tiles of 32 bytes, 64 for RGBA8 which stores an AR tile followed by a GB tile;
// CMPR = 2x2 groups of 4x4 S3TC-like blocks with GameCube interpolation rules).
#include "texdecode.h"

#include <algorithm>
#include <cstring>

namespace fzgx::render::tex {

namespace {

enum : uint32_t {
  F_I4 = 0x0, F_I8 = 0x1, F_IA4 = 0x2, F_IA8 = 0x3, F_RGB565 = 0x4, F_RGB5A3 = 0x5, F_RGBA8 = 0x6,
  F_C4 = 0x8, F_C8 = 0x9, F_C14X2 = 0xA, F_CMPR = 0xE,
  F_Z8 = 0x11, F_Z16 = 0x13, F_Z24X8 = 0x16,
  F_R4 = 0x20, F_RA4 = 0x22, F_RA8 = 0x23, F_YUVA8 = 0x26, F_A8 = 0x27, F_R8 = 0x28, F_G8 = 0x29, F_B8 = 0x2A,
  F_RG8 = 0x2B, F_GB8 = 0x2C, F_Z4 = 0x30, F_Z8M = 0x39, F_Z8L = 0x3A, F_Z16L = 0x3C,
};

// layout families
enum class Kind { Unknown, I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8, CMPR, C4, C8, C14X2 };

Kind kind_of(uint32_t fmt) {
  switch (fmt) {
    case F_I4: case F_R4: case F_Z4: return Kind::I4;
    case F_I8: case F_Z8: case F_A8: case F_R8: case F_G8: case F_B8: case F_Z8M: case F_Z8L: return Kind::I8;
    case F_IA4: case F_RA4: return Kind::IA4;
    case F_IA8: case F_Z16: case F_RA8: case F_RG8: case F_GB8: case F_Z16L: return Kind::IA8;
    case F_RGB565: return Kind::RGB565;
    case F_RGB5A3: return Kind::RGB5A3;
    case F_RGBA8: case F_Z24X8: case F_YUVA8: return Kind::RGBA8;
    case F_CMPR: return Kind::CMPR;
    case F_C4: return Kind::C4;
    case F_C8: return Kind::C8;
    case F_C14X2: return Kind::C14X2;
    default: return Kind::Unknown;
  }
}

inline uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }

inline void put(uint8_t* d, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
  d[0] = (uint8_t)r;
  d[1] = (uint8_t)g;
  d[2] = (uint8_t)b;
  d[3] = (uint8_t)a;
}

inline void rgb565(uint16_t v, uint8_t* d) { put(d, expand5(v >> 11), expand6((v >> 5) & 63), expand5(v & 31), 255); }

inline void rgb5a3(uint16_t v, uint8_t* d) {
  if (v & 0x8000)
    put(d, expand5((v >> 10) & 31), expand5((v >> 5) & 31), expand5(v & 31), 255);
  else
    put(d, expand4((v >> 8) & 15), expand4((v >> 4) & 15), expand4(v & 15), expand3((v >> 12) & 7));
}

inline void ia8(uint16_t v, uint8_t* d) { put(d, v & 0xFF, v & 0xFF, v & 0xFF, v >> 8); }

struct Palette {
  const uint8_t* data;
  uint32_t entries;
  uint32_t fmt;
  void lookup(uint32_t idx, uint8_t* d) const {
    if (!data || idx >= entries) {
      put(d, 0, 0, 0, 0);
      return;
    }
    decode_tlut_entry(be16(data + idx * 2), fmt, d);
  }
};

// Walks the tiles of an image; calls f(tile_ptr, x0, y0) for every tile.
template <typename F>
void for_tiles(int w, int h, int bw, int bh, int bytes, const uint8_t* src, F&& f) {
  const int tx = (w + bw - 1) / bw, ty = (h + bh - 1) / bh;
  for (int y = 0; y < ty; y++)
    for (int x = 0; x < tx; x++, src += bytes) f(src, x * bw, y * bh);
}

void cmpr_block(const uint8_t* s, uint8_t out[16][4]) {
  const uint16_t c0 = be16(s), c1 = be16(s + 2);
  uint8_t pal[4][4];
  rgb565(c0, pal[0]);
  rgb565(c1, pal[1]);
  if (c0 > c1) {
    // the GameCube blends 5/8 + 3/8 instead of the 2/3 + 1/3 of S3TC
    for (int k = 0; k < 3; k++) {
      pal[2][k] = (uint8_t)((pal[0][k] * 5 + pal[1][k] * 3) >> 3);
      pal[3][k] = (uint8_t)((pal[0][k] * 3 + pal[1][k] * 5) >> 3);
    }
    pal[2][3] = pal[3][3] = 255;
  } else {
    // three-colour mode: entry 3 is the average with alpha 0 (not black)
    for (int k = 0; k < 3; k++) pal[2][k] = pal[3][k] = (uint8_t)((pal[0][k] + pal[1][k]) >> 1);
    pal[2][3] = 255;
    pal[3][3] = 0;
  }
  for (int y = 0; y < 4; y++) {
    const uint8_t row = s[4 + y];
    for (int x = 0; x < 4; x++) std::memcpy(out[y * 4 + x], pal[(row >> (6 - 2 * x)) & 3], 4);
  }
}

}  // namespace

bool tiling(uint32_t fmt, Tiling& t) {
  switch (kind_of(fmt)) {
    case Kind::I4: case Kind::C4: case Kind::CMPR: t = {8, 8, 32}; return true;
    case Kind::I8: case Kind::IA4: case Kind::C8: t = {8, 4, 32}; return true;
    case Kind::IA8: case Kind::RGB565: case Kind::RGB5A3: case Kind::C14X2: t = {4, 4, 32}; return true;
    case Kind::RGBA8: t = {4, 4, 64}; return true;
    default: t = {}; return false;
  }
}

bool is_palette_format(uint32_t fmt) { return fmt == F_C4 || fmt == F_C8 || fmt == F_C14X2; }

uint32_t level_bytes(uint32_t fmt, int w, int h) {
  Tiling t;
  if (!tiling(fmt, t) || w <= 0 || h <= 0) return 0;
  return (uint32_t)(((w + t.block_w - 1) / t.block_w) * ((h + t.block_h - 1) / t.block_h) * t.block_bytes);
}

uint32_t image_bytes(uint32_t fmt, int w, int h, int levels) {
  uint32_t total = 0;
  for (int l = 0; l < levels; l++) {
    total += level_bytes(fmt, w, h);
    if (w == 1 && h == 1) break;
    w = std::max(1, w >> 1);
    h = std::max(1, h >> 1);
  }
  return total;
}

int max_levels(int w, int h) {
  int n = 1;
  while (w > 1 || h > 1) {
    w = std::max(1, w >> 1);
    h = std::max(1, h >> 1);
    n++;
  }
  return n;
}

void decode_tlut_entry(uint16_t v, uint32_t tlut_fmt, uint8_t out[4]) {
  switch (tlut_fmt) {
    case 0: ia8(v, out); break;
    case 1: rgb565(v, out); break;
    default: rgb5a3(v, out); break;
  }
}

bool decode(uint32_t fmt, const uint8_t* src, int w, int h, uint8_t* rgba, const uint8_t* tlut, uint32_t tlut_entries,
            uint32_t tlut_fmt) {
  const Kind k = kind_of(fmt);
  Tiling t;
  if (k == Kind::Unknown || !tiling(fmt, t) || w <= 0 || h <= 0) {
    for (int i = 0; i < w * h; i++) put(rgba + i * 4, 255, 0, 255, 255);
    return false;
  }
  const Palette pal{tlut, tlut_entries, tlut_fmt};
  auto px = [&](int x, int y) -> uint8_t* { return (x < w && y < h) ? rgba + ((size_t)y * w + x) * 4 : nullptr; };

  switch (k) {
    case Kind::I4:
      for_tiles(w, h, 8, 8, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 8; y++)
          for (int x = 0; x < 8; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) {
              const uint8_t v = b[y * 4 + x / 2];
              const uint8_t i = expand4((x & 1) ? (v & 15) : (v >> 4));
              put(d, i, i, i, i);
            }
      });
      break;
    case Kind::I8:
      for_tiles(w, h, 8, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 8; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) {
              const uint8_t i = b[y * 8 + x];
              put(d, i, i, i, i);
            }
      });
      break;
    case Kind::IA4:
      for_tiles(w, h, 8, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 8; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) {
              const uint8_t v = b[y * 8 + x], i = expand4(v & 15);
              put(d, i, i, i, expand4(v >> 4));
            }
      });
      break;
    case Kind::IA8:
      for_tiles(w, h, 4, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 4; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) ia8(be16(b + (y * 4 + x) * 2), d);
      });
      break;
    case Kind::RGB565:
      for_tiles(w, h, 4, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 4; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) rgb565(be16(b + (y * 4 + x) * 2), d);
      });
      break;
    case Kind::RGB5A3:
      for_tiles(w, h, 4, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 4; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) rgb5a3(be16(b + (y * 4 + x) * 2), d);
      });
      break;
    case Kind::RGBA8:
      for_tiles(w, h, 4, 4, 64, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 4; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) {
              const int i = (y * 4 + x) * 2;
              put(d, b[i + 1], b[32 + i], b[32 + i + 1], b[i]);
            }
      });
      break;
    case Kind::CMPR:
      for_tiles(w, h, 8, 8, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int sb = 0; sb < 4; sb++) {
          uint8_t blk[16][4];
          cmpr_block(b + sb * 8, blk);
          const int sx = x0 + (sb & 1) * 4, sy = y0 + (sb >> 1) * 4;
          for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++)
              if (uint8_t* d = px(sx + x, sy + y)) std::memcpy(d, blk[y * 4 + x], 4);
        }
      });
      break;
    case Kind::C4:
      for_tiles(w, h, 8, 8, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 8; y++)
          for (int x = 0; x < 8; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) {
              const uint8_t v = b[y * 4 + x / 2];
              pal.lookup((x & 1) ? (v & 15u) : (uint32_t)(v >> 4), d);
            }
      });
      break;
    case Kind::C8:
      for_tiles(w, h, 8, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 8; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) pal.lookup(b[y * 8 + x], d);
      });
      break;
    case Kind::C14X2:
      for_tiles(w, h, 4, 4, 32, src, [&](const uint8_t* b, int x0, int y0) {
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 4; x++)
            if (uint8_t* d = px(x0 + x, y0 + y)) pal.lookup(be16(b + (y * 4 + x) * 2) & 0x3FFFu, d);
      });
      break;
    default: break;
  }
  return true;
}

uint64_t hash_bytes(const void* data, size_t size, uint64_t seed) {
  constexpr uint64_t K1 = 0x9E3779B185EBCA87ull, K2 = 0xC2B2AE3D27D4EB4Full, K3 = 0x165667B19E3779F9ull;
  auto rotl = [](uint64_t v, int r) { return (v << r) | (v >> (64 - r)); };
  const uint8_t* p = (const uint8_t*)data;
  uint64_t a = seed + K1 + K2, b = seed + K2, c = seed, d = seed - K1;
  size_t i = 0;
  for (; i + 32 <= size; i += 32) {
    uint64_t w[4];
    std::memcpy(w, p + i, 32);
    a = rotl(a + w[0] * K2, 31) * K1;
    b = rotl(b + w[1] * K2, 31) * K1;
    c = rotl(c + w[2] * K2, 31) * K1;
    d = rotl(d + w[3] * K2, 31) * K1;
  }
  uint64_t h = rotl(a, 1) + rotl(b, 7) + rotl(c, 12) + rotl(d, 18) + (uint64_t)size * K3;
  for (; i + 8 <= size; i += 8) {
    uint64_t w;
    std::memcpy(&w, p + i, 8);
    h = rotl(h ^ (rotl(w * K2, 31) * K1), 27) * K1 + K3;
  }
  for (; i < size; i++) h = rotl(h ^ (p[i] * K3), 11) * K1;
  h ^= h >> 33;
  h *= K2;
  h ^= h >> 29;
  h *= K3;
  h ^= h >> 32;
  return h;
}

}  // namespace fzgx::render::tex
