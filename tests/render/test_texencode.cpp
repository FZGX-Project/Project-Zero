// Unit tests for the GX texel format encoder (src/render/gx/texencode.*), which writes an EFB copy read back into
// memory (gx.h GXPortCopyToMemory): for every format an EFB copy can have, encode then tex::decode gives the same
// texels back (also at odd sizes with partial tiles), texels sit at their tiled places, each channel is rounded to the
// format's nearest level, RGB5A3 follows the console encoder's opaque rule, and I8 at 320 x 224 is 71680 bytes.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "gx/texdecode.h"
#include "gx/texencode.h"

using namespace fzgx::render;

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    checks++;                                                                        \
    if (!(cond)) {                                                                   \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                    \
    }                                                                                \
  } while (0)

namespace {

// Every format a GXCopyTex can have (gx.h GXTexFmt and GX_CTF_* codes), with its name.
struct Fmt {
  uint32_t code;
  const char* name;
};
const Fmt kCopyFormats[] = {
    {0x00, "I4"},  {0x01, "I8"},    {0x02, "IA4"},   {0x03, "IA8"}, {0x04, "RGB565"}, {0x05, "RGB5A3"}, {0x06, "RGBA8"},
    {0x11, "Z8"},  {0x13, "Z16"},   {0x16, "Z24X8"}, {0x20, "R4"},  {0x22, "RA4"},    {0x23, "RA8"},    {0x26, "YUVA8"},
    {0x27, "A8"},  {0x28, "R8"},    {0x29, "G8"},    {0x2A, "B8"},  {0x2B, "RG8"},    {0x2C, "GB8"},    {0x30, "Z4"},
    {0x39, "Z8M"}, {0x3A, "Z8L"},   {0x3C, "Z16L"},
};

uint32_t g_seed = 12345;
uint8_t rnd() {
  g_seed = g_seed * 1103515245u + 12345u;
  return (uint8_t)(g_seed >> 16);
}

// Random texel bytes of a format. RGB5A3: translucent texels get a 3-bit alpha of at most 6 - the console's encoder
// never writes 7 there (it decodes to alpha 255, which the encoder writes opaque; checked separately).
std::vector<uint8_t> random_texels(uint32_t fmt, int w, int h) {
  std::vector<uint8_t> b(tex::level_bytes(fmt, w, h));
  for (uint8_t& v : b) v = rnd();
  if (fmt == 0x05)
    for (size_t i = 0; i + 1 < b.size(); i += 2)
      if (!(b[i] & 0x80) && ((b[i] >> 4) & 7) == 7) b[i] = (uint8_t)(b[i] & ~0x10);  // alpha 7 -> 6
  return b;
}

std::vector<uint8_t> decoded(uint32_t fmt, const std::vector<uint8_t>& texels, int w, int h) {
  std::vector<uint8_t> rgba((size_t)w * h * 4);
  tex::decode(fmt, texels.data(), w, h, rgba.data());
  return rgba;
}

// Encode -> decode gives the picture back, for whole tiles byte for byte, and the encoder writes exactly
// level_bytes (a guard byte after them stays).
void round_trip(const Fmt& f, int w, int h) {
  const std::vector<uint8_t> texels = random_texels(f.code, w, h);
  const std::vector<uint8_t> pic = decoded(f.code, texels, w, h);
  std::vector<uint8_t> enc(texels.size() + 1, 0xA5);
  const bool ok = tex::encode(f.code, pic.data(), w, h, enc.data());
  CHECK(ok);
  CHECK(enc.back() == 0xA5);
  enc.pop_back();
  const std::vector<uint8_t> again = decoded(f.code, enc, w, h);
  if (again != pic) {
    std::fprintf(stderr, "%s %dx%d: decode(encode(picture)) differs from the picture\n", f.name, w, h);
    failures++;
  }
  checks++;
  tex::Tiling t;
  tex::tiling(f.code, t);
  if (w % t.block_w == 0 && h % t.block_h == 0) {
    if (enc != texels) {
      std::fprintf(stderr, "%s %dx%d: encode(decode(texels)) differs from the texels\n", f.name, w, h);
      failures++;
    }
    checks++;
  }
}

// Texel (x, y)'s first byte in a tiled image of width w: tiles of block_w x block_h texels are stored row by row,
// the texels inside a tile row by row; `bits` per texel (RGBA8: 16 in each of its two half tiles).
size_t texel_byte(int x, int y, int w, int bw, int bh, int bits, int tile_bytes = 32) {
  const int tiles_x = (w + bw - 1) / bw;
  const int tile = (y / bh) * tiles_x + (x / bw), inner = (y % bh) * bw + (x % bw);
  return (size_t)tile * tile_bytes + (size_t)inner * bits / 8;
}

// The most a channel may move when rounded to the format's levels (half a level): 4 bits 8.5, 5 bits 4.1, 6 bits 2.0,
// 3 bits (RGB5A3's alpha) 18.2; 0 for the 8-bit formats.
int half_level(uint32_t fmt) {
  switch (fmt) {
    case 0x05: return 18;
    case 0x04: return 4;
    case 0x00: case 0x20: case 0x30: case 0x02: case 0x22: return 8;
    default: return 0;
  }
}

std::vector<uint8_t> flat(int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  std::vector<uint8_t> p((size_t)w * h * 4);
  for (size_t i = 0; i < p.size(); i += 4) p[i] = r, p[i + 1] = g, p[i + 2] = b, p[i + 3] = a;
  return p;
}

void set_px(std::vector<uint8_t>& p, int w, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  uint8_t* d = &p[((size_t)y * w + x) * 4];
  d[0] = r, d[1] = g, d[2] = b, d[3] = a;
}

}  // namespace

int main() {
  // every copy format: whole tiles, odd sizes with partial tiles, one texel
  for (const Fmt& f : kCopyFormats) {
    CHECK(tex::can_encode(f.code));
    const int sizes[][2] = {{16, 8}, {24, 16}, {13, 7}, {5, 3}, {1, 1}, {33, 9}};
    for (const auto& s : sizes) round_trip(f, s[0], s[1]);
  }

  // not copy formats: refused, the destination untouched
  for (uint32_t fmt : {0x07u, 0x08u, 0x09u, 0x0Au, 0x0Eu, 0x40u}) {
    uint8_t d[64];
    std::memset(d, 0x5A, sizeof d);
    const std::vector<uint8_t> p = flat(4, 4, 1, 2, 3, 4);
    CHECK(!tex::can_encode(fmt));
    CHECK(!tex::encode(fmt, p.data(), 4, 4, d));
    CHECK(d[0] == 0x5A && d[63] == 0x5A);
  }
  {  // no picture
    uint8_t d[4] = {1, 2, 3, 4};
    const std::vector<uint8_t> p = flat(1, 1, 0, 0, 0, 0);
    CHECK(!tex::encode(0x01, p.data(), 0, 4, d) && d[0] == 1);
  }

  // the staff roll's race capture: I8 at 320 x 224 is 71680 bytes; the texels at their tiled places
  {
    const int w = 320, h = 224;
    CHECK(tex::level_bytes(0x01, w, h) == 71680);
    std::vector<uint8_t> p = flat(w, h, 16, 16, 16, 16);  // (copy.frag writes an intensity into every channel)
    set_px(p, w, 0, 0, 210, 210, 210, 210);
    set_px(p, w, 9, 5, 41, 41, 41, 41);
    set_px(p, w, 319, 223, 235, 235, 235, 235);
    std::vector<uint8_t> d(71680 + 1, 0xA5);
    CHECK(tex::encode(0x01, p.data(), w, h, d.data()));
    CHECK(d[71680] == 0xA5);
    CHECK(d[0] == 210);
    CHECK(d[texel_byte(9, 5, w, 8, 4, 8)] == 41);  // tile 41 (row 1, column 1), its row 1, column 1: byte 1321
    CHECK(texel_byte(9, 5, w, 8, 4, 8) == 1321);
    CHECK(d[71679] == 235);  // the last texel of the last tile
    CHECK(d[1] == 16 && d[1320] == 16);
  }
  // I4: two texels a byte, the left one in the high half; rounded to the nearest of 16 levels (v * 15 / 255)
  {
    std::vector<uint8_t> p = flat(8, 8, 0, 0, 0, 0);
    set_px(p, 8, 0, 0, 255, 255, 255, 255);
    set_px(p, 8, 1, 0, 17, 17, 17, 17);
    set_px(p, 8, 2, 1, 25, 25, 25, 25);  // 25 * 15 / 255 = 1.47 -> 1
    set_px(p, 8, 3, 1, 26, 26, 26, 26);  // 1.53 -> 2
    uint8_t d[32];
    CHECK(tex::encode(0x00, p.data(), 8, 8, d));
    CHECK(d[0] == 0xF1);
    CHECK(d[5] == 0x12);  // row 1 starts at byte 4; texels 2 and 3 are its second byte
  }
  // IA8 (also Z16, RG8 ...): the alpha first, then the intensity; IA4: alpha in the high half
  {
    std::vector<uint8_t> p = flat(8, 8, 0, 0, 0, 0);
    set_px(p, 8, 5, 6, 0x34, 0x34, 0x34, 0x12);
    uint8_t d[128];
    CHECK(tex::encode(0x03, p.data(), 8, 8, d));
    const size_t o = texel_byte(5, 6, 8, 4, 4, 16);
    CHECK(o == 114);
    CHECK(d[o] == 0x12 && d[o + 1] == 0x34);
    uint8_t d4[64];
    std::vector<uint8_t> q = flat(8, 4, 0x88, 0x88, 0x88, 0xFF);
    CHECK(tex::encode(0x02, q.data(), 8, 4, d4));
    CHECK(d4[0] == 0xF8);  // alpha 15, intensity 0x88 * 15 / 255 = 8
  }
  // RGB565 big-endian; RGB5A3 opaque from alpha 0xE0 on (the console's encoder), else 3-bit alpha and 4-bit colour
  {
    const std::vector<uint8_t> p = flat(4, 4, 255, 255, 0, 255);
    uint8_t d[32];
    CHECK(tex::encode(0x04, p.data(), 4, 4, d));
    CHECK(d[0] == 0xFF && d[1] == 0xE0);
    std::vector<uint8_t> q = flat(4, 4, 255, 0, 0, 0xE0);
    set_px(q, 4, 1, 0, 255, 0, 0, 0xDF);
    set_px(q, 4, 2, 0, 0x11, 0x22, 0x33, 0x92);  // alpha 146 = 4 of 7, colour 1, 2, 3 of 15
    CHECK(tex::encode(0x05, q.data(), 4, 4, d));
    CHECK(d[0] == 0xFC && d[1] == 0x00);  // 1 11111 00000 00000
    CHECK(d[2] == 0x6F && d[3] == 0x00);  // 0 110 1111 0000 0000: alpha 0xDF -> 6 of 7
    CHECK(d[4] == 0x41 && d[5] == 0x23);
    // a translucent texel with the 3-bit alpha 7 decodes to alpha 255 and comes back opaque (within a level)
    const uint8_t t7[32] = {0x7F, 0xFF};
    std::vector<uint8_t> pic((size_t)4 * 4 * 4);
    tex::decode(0x05, t7, 4, 4, pic.data());
    CHECK(pic[3] == 255);
    CHECK(tex::encode(0x05, pic.data(), 4, 4, d));
    CHECK((d[0] & 0x80) != 0);
  }
  // RGBA8 (also Z24X8, YUVA8): AR pairs in the first 32 bytes of a tile, GB pairs in the second
  {
    std::vector<uint8_t> p = flat(8, 4, 0, 0, 0, 0);
    set_px(p, 8, 1, 2, 0x11, 0x22, 0x33, 0x44);
    set_px(p, 8, 4, 0, 0x55, 0x66, 0x77, 0x88);
    uint8_t d[128];
    CHECK(tex::encode(0x06, p.data(), 8, 4, d));
    CHECK(d[18] == 0x44 && d[19] == 0x11 && d[50] == 0x22 && d[51] == 0x33);  // texel 9 of tile 0
    CHECK(d[64] == 0x88 && d[65] == 0x55 && d[96] == 0x66 && d[97] == 0x77);  // texel 0 of tile 1
  }
  // any RGBA8 picture (an average of an internal-resolution copy is not in the format's precision): each channel the
  // format keeps comes back within half a level
  for (const Fmt& f : kCopyFormats) {
    const int w = 12, h = 8;
    std::vector<uint8_t> p((size_t)w * h * 4);
    for (uint8_t& v : p) v = rnd();
    std::vector<uint8_t> d(tex::level_bytes(f.code, w, h));
    CHECK(tex::encode(f.code, p.data(), w, h, d.data()));
    const std::vector<uint8_t> back = decoded(f.code, d, w, h);
    int worst = 0;
    for (size_t i = 0; i < p.size(); i += 4) {
      const int r = p[i], g = p[i + 1], b = p[i + 2], a = p[i + 3];
      auto diff = [&](int got, int want) { worst = std::max(worst, std::abs(got - want)); };
      switch (f.code) {
        case 0x00: case 0x20: case 0x30: diff(back[i], r); break;
        case 0x02: case 0x22: diff(back[i], r); diff(back[i + 3], a); break;
        case 0x04: diff(back[i], r); diff(back[i + 1], g); diff(back[i + 2], b); break;
        case 0x05:
          if (a >= 0xE0) {
            diff(back[i], r), diff(back[i + 1], g), diff(back[i + 2], b);
          } else {
            diff(back[i], r), diff(back[i + 1], g), diff(back[i + 2], b), diff(back[i + 3], a);
          }
          break;
        case 0x03: case 0x13: case 0x23: case 0x2B: case 0x2C: case 0x3C:
          if (back[i] != r || back[i + 3] != a) worst = 999;
          break;
        case 0x06: case 0x16: case 0x26:
          if (std::memcmp(&back[i], &p[i], 4) != 0) worst = 999;
          break;
        default:
          if (back[i] != r) worst = 999;  // 8-bit one-channel formats: exact
          break;
      }
    }
    const int limit = half_level(f.code);
    if (worst > limit) {
      std::fprintf(stderr, "%s: an encoded channel is %d away from the input (at most %d)\n", f.name, worst, limit);
      failures++;
    }
    checks++;
  }

  std::printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
