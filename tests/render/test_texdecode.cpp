// Unit tests for the GX texel format decoders (src/render/gx/texdecode.*). The test encodes
// hand-made texels with its own tiling helpers and checks the decoded RGBA8 values.
#include <cstdio>
#include <cstring>
#include <vector>

#include "gx/texdecode.h"

using namespace fzgx::render;

static int failures = 0;
#define CHECK(cond)                                                                  \
  do {                                                                               \
    if (!(cond)) {                                                                   \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                    \
    }                                                                                \
  } while (0)

namespace {

struct Rgba {
  int r, g, b, a;
};

Rgba at(const std::vector<uint8_t>& img, int w, int x, int y) {
  const uint8_t* p = &img[((size_t)y * w + x) * 4];
  return {p[0], p[1], p[2], p[3]};
}

bool eq(Rgba c, int r, int g, int b, int a) { return c.r == r && c.g == g && c.b == b && c.a == a; }

// Bit offset of texel (x, y) inside a tiled image: 32-byte tiles are stored row by row, texels
// inside a tile row by row. bits = bits per texel (4, 8, 16).
size_t texel_bit_offset(int x, int y, int w, int bw, int bh, int bits) {
  const int tiles_x = (w + bw - 1) / bw;
  const int tile = (y / bh) * tiles_x + (x / bw);
  const int inner = (y % bh) * bw + (x % bw);
  return (size_t)tile * 32 * 8 + (size_t)inner * bits;
}

void put4(std::vector<uint8_t>& d, int x, int y, int w, uint8_t v) {
  const size_t bit = texel_bit_offset(x, y, w, 8, 8, 4);
  uint8_t& b = d[bit / 8];
  if ((bit / 4) % 2 == 0)
    b = (uint8_t)((b & 0x0F) | (v << 4));
  else
    b = (uint8_t)((b & 0xF0) | (v & 15));
}
void put8(std::vector<uint8_t>& d, int x, int y, int w, uint8_t v) { d[texel_bit_offset(x, y, w, 8, 4, 8) / 8] = v; }
void put16(std::vector<uint8_t>& d, int x, int y, int w, uint16_t v) {
  const size_t o = texel_bit_offset(x, y, w, 4, 4, 16) / 8;
  d[o] = (uint8_t)(v >> 8);  // big-endian
  d[o + 1] = (uint8_t)v;
}

int e4(int v) { return v * 17; }
int e5(int v) { return (v << 3) | (v >> 2); }
int e6(int v) { return (v << 2) | (v >> 4); }
int e3(int v) { return (v << 5) | (v << 2) | (v >> 1); }

void test_sizes() {
  tex::Tiling t;
  CHECK(tex::tiling(0x0, t) && t.block_w == 8 && t.block_h == 8 && t.block_bytes == 32);  // I4
  CHECK(tex::tiling(0x1, t) && t.block_w == 8 && t.block_h == 4);                          // I8
  CHECK(tex::tiling(0x3, t) && t.block_w == 4 && t.block_h == 4 && t.block_bytes == 32);  // IA8
  CHECK(tex::tiling(0x6, t) && t.block_w == 4 && t.block_h == 4 && t.block_bytes == 64);  // RGBA8
  CHECK(tex::tiling(0xE, t) && t.block_w == 8 && t.block_h == 8 && t.block_bytes == 32);  // CMPR
  CHECK(tex::tiling(0xA, t) && t.block_w == 4 && t.block_h == 4);                          // C14X2
  CHECK(tex::tiling(0x16, t) && t.block_bytes == 64);                                      // Z24X8
  CHECK(!tex::tiling(0x7, t));
  CHECK(tex::level_bytes(0x6, 4, 4) == 64);
  CHECK(tex::level_bytes(0x6, 5, 3) == 128);  // 2x1 tiles
  CHECK(tex::level_bytes(0x0, 1, 1) == 32);
  CHECK(tex::level_bytes(0x1, 16, 8) == 128);
  // CMPR 16x16 with three levels: 4 tiles + 1 tile + 1 (padded) tile
  CHECK(tex::image_bytes(0xE, 16, 16, 3) == 192);
  CHECK(tex::image_bytes(0x4, 64, 32, 7) == 64 * 32 * 2 + 32 * 16 * 2 + 16 * 8 * 2 + 8 * 4 * 2 + 32 + 32 + 32);
  CHECK(tex::max_levels(1, 1) == 1);
  CHECK(tex::max_levels(256, 64) == 9);
  CHECK(tex::is_palette_format(0x8) && tex::is_palette_format(0x9) && tex::is_palette_format(0xA));
  CHECK(!tex::is_palette_format(0xE));
}

void test_i4() {
  const int w = 16, h = 8;
  std::vector<uint8_t> d(tex::level_bytes(0x0, w, h));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) put4(d, x, y, w, (uint8_t)((x + y) & 15));
  std::vector<uint8_t> out(w * h * 4);
  CHECK(tex::decode(0x0, d.data(), w, h, out.data()));
  bool ok = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const int v = e4((x + y) & 15);
      ok &= eq(at(out, w, x, y), v, v, v, v);
    }
  CHECK(ok);
  // the first byte holds texel (0,0) in the high and (1,0) in the low nibble
  std::vector<uint8_t> one(32, 0);
  one[0] = 0x3C;
  std::vector<uint8_t> o2(8 * 8 * 4);
  tex::decode(0x0, one.data(), 8, 8, o2.data());
  CHECK(eq(at(o2, 8, 0, 0), 0x33, 0x33, 0x33, 0x33));
  CHECK(eq(at(o2, 8, 1, 0), 0xCC, 0xCC, 0xCC, 0xCC));
}

void test_i8_ia4() {
  const int w = 16, h = 8;
  std::vector<uint8_t> d(tex::level_bytes(0x1, w, h));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) put8(d, x, y, w, (uint8_t)(x * 16 + y));
  std::vector<uint8_t> out(w * h * 4);
  CHECK(tex::decode(0x1, d.data(), w, h, out.data()));
  bool ok = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const int v = x * 16 + y;
      ok &= eq(at(out, w, x, y), v, v, v, v);
    }
  CHECK(ok);
  // the same bytes as IA4: high nibble alpha, low nibble intensity
  CHECK(tex::decode(0x2, d.data(), w, h, out.data()));
  ok = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const int i = e4(y & 15), a = e4(x & 15);
      ok &= eq(at(out, w, x, y), i, i, i, a);
    }
  CHECK(ok);
}

void test_16bit() {
  const int w = 8, h = 8;
  std::vector<uint8_t> d(tex::level_bytes(0x3, w, h));
  // IA8: high byte alpha, low byte intensity
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) put16(d, x, y, w, (uint16_t)(((x * 30) << 8) | (y * 20)));
  std::vector<uint8_t> out(w * h * 4);
  CHECK(tex::decode(0x3, d.data(), w, h, out.data()));
  bool ok = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) ok &= eq(at(out, w, x, y), y * 20, y * 20, y * 20, x * 30);
  CHECK(ok);

  // RGB565
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) put16(d, x, y, w, (uint16_t)((x * 4) << 11 | (y * 8) << 5 | (x + y)));
  CHECK(tex::decode(0x4, d.data(), w, h, out.data()));
  ok = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) ok &= eq(at(out, w, x, y), e5(x * 4), e6(y * 8), e5(x + y), 255);
  CHECK(ok);

  // RGB5A3: top bit set = RGB555 opaque, clear = ARGB3444
  put16(d, 0, 0, w, 0x8000 | (31 << 10) | (1 << 5) | 16);
  put16(d, 1, 0, w, (uint16_t)((5 << 12) | (0xA << 8) | (0x3 << 4) | 0xF));
  put16(d, 2, 0, w, 0x0000);
  CHECK(tex::decode(0x5, d.data(), w, h, out.data()));
  CHECK(eq(at(out, w, 0, 0), 255, e5(1), e5(16), 255));
  CHECK(eq(at(out, w, 1, 0), 0xAA, 0x33, 0xFF, e3(5)));
  CHECK(eq(at(out, w, 2, 0), 0, 0, 0, 0));
  CHECK(e3(7) == 255 && e3(0) == 0 && e3(4) == 146);
}

void test_rgba8() {
  // 5x3 image -> 2x1 tiles of 64 bytes; each tile: 16 AR pairs, then 16 GB pairs
  const int w = 5, h = 3;
  std::vector<uint8_t> d(tex::level_bytes(0x6, w, h));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const int tile = x / 4, i = (y % 4) * 4 + (x % 4);
      uint8_t* t = &d[tile * 64];
      t[i * 2] = (uint8_t)(200 + x);         // A
      t[i * 2 + 1] = (uint8_t)(10 * x);      // R
      t[32 + i * 2] = (uint8_t)(10 * y);     // G
      t[32 + i * 2 + 1] = (uint8_t)(x + y);  // B
    }
  std::vector<uint8_t> out(w * h * 4);
  CHECK(tex::decode(0x6, d.data(), w, h, out.data()));
  bool ok = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) ok &= eq(at(out, w, x, y), 10 * x, 10 * y, x + y, 200 + x);
  CHECK(ok);
}

void test_cmpr() {
  // 8x8 = one tile of four 4x4 blocks (top-left, top-right, bottom-left, bottom-right)
  std::vector<uint8_t> d(32, 0);
  auto block = [&](int n, uint16_t c0, uint16_t c1, uint32_t idx) {
    uint8_t* b = &d[n * 8];
    b[0] = (uint8_t)(c0 >> 8);
    b[1] = (uint8_t)c0;
    b[2] = (uint8_t)(c1 >> 8);
    b[3] = (uint8_t)c1;
    b[4] = (uint8_t)(idx >> 24);
    b[5] = (uint8_t)(idx >> 16);
    b[6] = (uint8_t)(idx >> 8);
    b[7] = (uint8_t)idx;
  };
  // block 0: four-colour mode (c0 > c1): white / black, row 0 = indices 0,1,2,3
  block(0, 0xFFFF, 0x0000, 0x1B000000u);
  // block 1: three-colour mode (c0 <= c1): index 3 = average colour with alpha 0
  block(1, 0x0000, 0xF800, 0xFFFFFFFFu);
  // block 2: all index 1
  block(2, 0x001F, 0x07E0, 0x55555555u);
  // block 3: all index 0
  block(3, 0x07E0, 0x001F, 0x00000000u);
  std::vector<uint8_t> out(8 * 8 * 4);
  CHECK(tex::decode(0xE, d.data(), 8, 8, out.data()));
  CHECK(eq(at(out, 8, 0, 0), 255, 255, 255, 255));
  CHECK(eq(at(out, 8, 1, 0), 0, 0, 0, 255));
  // GameCube interpolation: 5/8 + 3/8
  CHECK(eq(at(out, 8, 2, 0), (255 * 5) >> 3, (255 * 5) >> 3, (255 * 5) >> 3, 255));
  CHECK(eq(at(out, 8, 3, 0), (255 * 3) >> 3, (255 * 3) >> 3, (255 * 3) >> 3, 255));
  CHECK(eq(at(out, 8, 0, 1), 255, 255, 255, 255));  // row 1 indices are 0
  CHECK(eq(at(out, 8, 4, 0), 127, 0, 0, 0));        // block 1: transparent average
  CHECK(eq(at(out, 8, 7, 3), 127, 0, 0, 0));
  CHECK(eq(at(out, 8, 0, 4), 0, 255, 0, 255));      // block 2 (bottom-left): c1 = green
  CHECK(eq(at(out, 8, 7, 7), 0, 255, 0, 255));      // block 3 (bottom-right): c0 = green
}

void test_palette() {
  // palettes: big-endian 16-bit entries
  std::vector<uint8_t> pal_ia8 = {0x80, 0x40, 0xFF, 0x10};             // (a=0x80,i=0x40), (a=0xFF,i=0x10)
  std::vector<uint8_t> pal_565 = {0xF8, 0x00, 0x07, 0xE0, 0x00, 0x1F};  // red, green, blue
  std::vector<uint8_t> pal_5a3 = {0xFC, 0x00, 0x30, 0x0F};              // opaque red, alpha-3 blue
  uint8_t c[4];
  tex::decode_tlut_entry(0x8040, 0, c);
  CHECK(c[0] == 0x40 && c[3] == 0x80);
  tex::decode_tlut_entry(0x07E0, 1, c);
  CHECK(c[0] == 0 && c[1] == 255 && c[2] == 0 && c[3] == 255);

  // C4 8x8 with indices x % 3, RGB565 palette
  std::vector<uint8_t> d4(32, 0);
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) put4(d4, x, y, 8, (uint8_t)(x % 3));
  std::vector<uint8_t> out(8 * 8 * 4);
  CHECK(tex::decode(0x8, d4.data(), 8, 8, out.data(), pal_565.data(), 3, 1));
  CHECK(eq(at(out, 8, 0, 5), 255, 0, 0, 255));
  CHECK(eq(at(out, 8, 1, 5), 0, 255, 0, 255));
  CHECK(eq(at(out, 8, 2, 5), 0, 0, 255, 255));
  // index beyond the palette: transparent black
  put4(d4, 3, 3, 8, 9);
  CHECK(tex::decode(0x8, d4.data(), 8, 8, out.data(), pal_565.data(), 3, 1));
  CHECK(eq(at(out, 8, 3, 3), 0, 0, 0, 0));

  // C8 8x4 with IA8 palette
  std::vector<uint8_t> d8(32, 0);
  put8(d8, 5, 2, 8, 1);
  CHECK(tex::decode(0x9, d8.data(), 8, 4, out.data(), pal_ia8.data(), 2, 0));
  CHECK(eq(at(out, 8, 0, 0), 0x40, 0x40, 0x40, 0x80));
  CHECK(eq(at(out, 8, 5, 2), 0x10, 0x10, 0x10, 0xFF));

  // C14X2 4x4: 14-bit index, top two bits ignored; RGB5A3 palette
  std::vector<uint8_t> d14(32, 0);
  put16(d14, 1, 1, 4, 0xC001);
  CHECK(tex::decode(0xA, d14.data(), 4, 4, out.data(), pal_5a3.data(), 2, 2));
  CHECK(eq(at(out, 4, 0, 0), 255, 0, 0, 255));
  CHECK(eq(at(out, 4, 1, 1), 0, 0, 255, e3(3)));
}

void test_copy_and_z_formats() {
  // copy/Z formats share the memory layouts of the basic formats
  std::vector<uint8_t> d(32, 0);
  put8(d, 0, 0, 8, 0x7B);
  std::vector<uint8_t> a(8 * 4 * 4), b(8 * 4 * 4);
  CHECK(tex::decode(0x1, d.data(), 8, 4, a.data()));
  for (uint32_t f : {0x28u, 0x29u, 0x2Au, 0x27u, 0x11u, 0x39u, 0x3Au}) {
    CHECK(tex::decode(f, d.data(), 8, 4, b.data()));
    CHECK(a == b);
  }
  // unknown format: magenta, returns false
  std::vector<uint8_t> o(4 * 4 * 4);
  CHECK(!tex::decode(0x7, d.data(), 4, 4, o.data()));
  CHECK(eq(at(o, 4, 3, 3), 255, 0, 255, 255));
}

void test_hash() {
  std::vector<uint8_t> x(1000);
  for (size_t i = 0; i < x.size(); i++) x[i] = (uint8_t)(i * 7);
  const uint64_t h1 = tex::hash_bytes(x.data(), x.size());
  CHECK(h1 == tex::hash_bytes(x.data(), x.size()));
  x[999] ^= 1;
  CHECK(h1 != tex::hash_bytes(x.data(), x.size()));
  x[999] ^= 1;
  x[3] ^= 0x80;
  CHECK(h1 != tex::hash_bytes(x.data(), x.size()));
  CHECK(tex::hash_bytes(x.data(), 10) != tex::hash_bytes(x.data(), 11));
}

}  // namespace

int main() {
  test_sizes();
  test_i4();
  test_i8_ia4();
  test_16bit();
  test_rgba8();
  test_cmpr();
  test_palette();
  test_copy_and_z_formats();
  test_hash();
  if (failures) {
    std::fprintf(stderr, "test_texdecode: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("test_texdecode: all passed\n");
  return 0;
}
