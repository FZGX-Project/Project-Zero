// GameCube texture formats: sizes and decoding of the tiled big-endian GX texel formats to RGBA8.
// Pure functions without renderer state (unit tested in tests/render/test_texdecode.cpp).
#pragma once

#include <cstddef>
#include <cstdint>

namespace fzgx::render::tex {

// Format codes are the GXTexFmt / GXCITexFmt values of gx.h (copy formats GX_CTF_* included).
struct Tiling {
  int block_w = 0, block_h = 0, block_bytes = 0;
};

// False for unknown format codes.
bool tiling(uint32_t fmt, Tiling& t);
bool is_palette_format(uint32_t fmt);
// Bytes of one mip level (padded to whole tiles); 0 for unknown formats.
uint32_t level_bytes(uint32_t fmt, int width, int height);
// Bytes of `levels` mip levels stored one after the other.
uint32_t image_bytes(uint32_t fmt, int width, int height, int levels);
// Number of mip levels a w x h texture can have (down to 1x1).
int max_levels(int width, int height);

// Palette (TLUT) formats: GX_TL_IA8 = 0, GX_TL_RGB565 = 1, GX_TL_RGB5A3 = 2.
// Decodes one 16-bit palette entry (big-endian value already assembled) to RGBA8.
void decode_tlut_entry(uint16_t value, uint32_t tlut_fmt, uint8_t out[4]);

// Decodes one mip level. `src` points at the level's first tile, `rgba` receives width*height*4
// bytes (rows top-down). For palette formats `tlut` holds `tlut_entries` big-endian 16-bit entries
// in `tlut_fmt`; indices beyond the palette decode as transparent black. Returns false for an
// unknown format (the output is filled with magenta then).
bool decode(uint32_t fmt, const uint8_t* src, int width, int height, uint8_t* rgba, const uint8_t* tlut = nullptr,
            uint32_t tlut_entries = 0, uint32_t tlut_fmt = 0);

// Bit expansion helpers (exact GX conversions).
inline uint8_t expand3(uint32_t v) { return (uint8_t)((v << 5) | (v << 2) | (v >> 1)); }
inline uint8_t expand4(uint32_t v) { return (uint8_t)((v << 4) | v); }
inline uint8_t expand5(uint32_t v) { return (uint8_t)((v << 3) | (v >> 2)); }
inline uint8_t expand6(uint32_t v) { return (uint8_t)((v << 2) | (v >> 4)); }

// Fast 64-bit hash of a byte range (texture cache validation; not cryptographic).
uint64_t hash_bytes(const void* data, size_t size, uint64_t seed = 0);

}  // namespace fzgx::render::tex
