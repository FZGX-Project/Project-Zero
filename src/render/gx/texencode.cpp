// RGBA8 -> GX texel formats, the reverse of texdecode.cpp for the formats an EFB copy can have: the same tiles (32
// bytes, 64 for RGBA8 = an AR tile followed by a GB tile) and the same channel use, each channel rounded to the
// format's nearest level, so that decode(encode(picture)) is the picture again wherever it was already in the format's
// precision (texencode.h).
#include "texencode.h"

#include <cstring>

#include "texdecode.h"

namespace fzgx::render::tex {

namespace {

// The layout families of the copy formats (texdecode.cpp kind_of has the same grouping for decoding).
enum class Family { None, I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8 };

Family family_of(uint32_t fmt) {
  switch (fmt) {
    // I4, R4, Z4
    case 0x00: case 0x20: case 0x30: return Family::I4;
    // I8, Z8, A8, R8, G8, B8, Z8M, Z8L
    case 0x01: case 0x11: case 0x27: case 0x28: case 0x29: case 0x2A: case 0x39: case 0x3A: return Family::I8;
    // IA4, RA4
    case 0x02: case 0x22: return Family::IA4;
    // IA8, Z16, RA8, RG8, GB8, Z16L
    case 0x03: case 0x13: case 0x23: case 0x2B: case 0x2C: case 0x3C: return Family::IA8;
    case 0x04: return Family::RGB565;
    case 0x05: return Family::RGB5A3;
    // RGBA8, Z24X8, YUVA8
    case 0x06: case 0x16: case 0x26: return Family::RGBA8;
    default: return Family::None;
  }
}

// One 8-bit channel to the nearest of a format's levels (the decoder's expand3/4/5/6 bring it back).
inline uint32_t to3(uint32_t v) { return (v * 7 + 127) / 255; }
inline uint32_t to4(uint32_t v) { return (v * 15 + 127) / 255; }
inline uint32_t to5(uint32_t v) { return (v * 31 + 127) / 255; }
inline uint32_t to6(uint32_t v) { return (v * 63 + 127) / 255; }

inline void put16(uint8_t* d, uint32_t v) {
  d[0] = (uint8_t)(v >> 8);
  d[1] = (uint8_t)v;
}

}  // namespace

bool can_encode(uint32_t fmt) { return family_of(fmt) != Family::None; }

bool encode(uint32_t fmt, const uint8_t* rgba, int w, int h, uint8_t* dst) {
  const Family f = family_of(fmt);
  Tiling t;
  if (f == Family::None || !tiling(fmt, t) || w <= 0 || h <= 0) return false;
  const uint32_t bytes = level_bytes(fmt, w, h);
  std::memset(dst, 0, bytes);  // (texels of partial tiles beyond the picture stay 0)
  const int tiles_x = (w + t.block_w - 1) / t.block_w, tiles_y = (h + t.block_h - 1) / t.block_h;
  uint8_t* tile = dst;
  for (int ty = 0; ty < tiles_y; ty++) {
    for (int tx = 0; tx < tiles_x; tx++, tile += t.block_bytes) {
      for (int y = 0; y < t.block_h; y++) {
        const int py = ty * t.block_h + y;
        if (py >= h) break;
        for (int x = 0; x < t.block_w; x++) {
          const int px = tx * t.block_w + x;
          if (px >= w) break;
          const uint8_t* p = rgba + ((size_t)py * w + px) * 4;
          switch (f) {
            case Family::I4: {  // two texels a byte, the left one in the high half
              uint8_t& b = tile[y * 4 + x / 2];
              b = (uint8_t)(b | (to4(p[0]) << ((x & 1) ? 0 : 4)));
              break;
            }
            case Family::I8: tile[y * 8 + x] = p[0]; break;
            case Family::IA4: tile[y * 8 + x] = (uint8_t)((to4(p[3]) << 4) | to4(p[0])); break;
            case Family::IA8:
              tile[(y * 4 + x) * 2] = p[3];
              tile[(y * 4 + x) * 2 + 1] = p[0];
              break;
            case Family::RGB565: put16(tile + (y * 4 + x) * 2, (to5(p[0]) << 11) | (to6(p[1]) << 5) | to5(p[2])); break;
            case Family::RGB5A3:
              if (p[3] >= 0xE0)
                put16(tile + (y * 4 + x) * 2, 0x8000u | (to5(p[0]) << 10) | (to5(p[1]) << 5) | to5(p[2]));
              else
                put16(tile + (y * 4 + x) * 2, (to3(p[3]) << 12) | (to4(p[0]) << 8) | (to4(p[1]) << 4) | to4(p[2]));
              break;
            case Family::RGBA8: {  // AR pairs in the first 32 bytes of the tile, GB pairs in the second
              const int i = (y * 4 + x) * 2;
              tile[i] = p[3];
              tile[i + 1] = p[0];
              tile[32 + i] = p[1];
              tile[32 + i + 1] = p[2];
              break;
            }
            case Family::None: break;
          }
        }
      }
    }
  }
  return true;
}

}  // namespace fzgx::render::tex
