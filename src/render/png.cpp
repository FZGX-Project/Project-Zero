// Minimal PNG writer: RGBA8, per-row adaptive filter, zlib stream with one fixed-Huffman deflate
// block (LZ77 with hash chains). Written for screenshots and the texture dump tool.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "render.h"

namespace fzgx::render {

namespace {

struct CrcTable {
  uint32_t t[256];
  CrcTable() {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t v = i;
      for (int k = 0; k < 8; k++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
      t[i] = v;
    }
  }
};

uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0) {
  static const CrcTable table;  // thread-safe initialisation
  const uint32_t* crc_table = table.t;
  c = ~c;
  for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
  return ~c;
}

struct BitWriter {
  std::vector<uint8_t>& out;
  uint32_t acc = 0;
  int n = 0;
  void bits(uint32_t v, int count) {  // LSB first
    acc |= v << n;
    n += count;
    while (n >= 8) {
      out.push_back((uint8_t)acc);
      acc >>= 8;
      n -= 8;
    }
  }
  void huff(uint32_t code, int len) {  // Huffman codes go MSB first
    uint32_t r = 0;
    for (int i = 0; i < len; i++) r |= ((code >> i) & 1u) << (len - 1 - i);
    bits(r, len);
  }
  void flush() {
    if (n > 0) out.push_back((uint8_t)acc);
    acc = 0;
    n = 0;
  }
};

void lit(BitWriter& bw, uint32_t v) {
  if (v < 144) bw.huff(0x30 + v, 8);
  else if (v < 256) bw.huff(0x190 + (v - 144), 9);
  else if (v < 280) bw.huff(v - 256, 7);
  else bw.huff(0xC0 + (v - 280), 8);
}

const uint16_t kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

void match(BitWriter& bw, int len, int dist) {
  int li = 28;
  while (kLenBase[li] > len) li--;
  lit(bw, 257 + li);
  if (kLenExtra[li]) bw.bits(len - kLenBase[li], kLenExtra[li]);
  int di = 29;
  while (kDistBase[di] > dist) di--;
  bw.huff(di, 5);
  if (kDistExtra[di]) bw.bits(dist - kDistBase[di], kDistExtra[di]);
}

void deflate_fixed(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
  constexpr int kHashBits = 15, kWindow = 32768, kMaxChain = 24;
  std::vector<int32_t> head(1 << kHashBits, -1), prev(n ? n : 1, -1);
  BitWriter bw{out};
  bw.bits(1, 1);  // final block
  bw.bits(1, 2);  // fixed Huffman
  auto hash = [&](size_t i) { return ((src[i] << 10) ^ (src[i + 1] << 5) ^ src[i + 2]) & ((1 << kHashBits) - 1); };
  size_t i = 0;
  while (i < n) {
    int best_len = 0, best_dist = 0;
    if (i + 3 <= n) {
      const int h = hash(i);
      int32_t cand = head[h];
      int chain = 0;
      const size_t max_len = std::min<size_t>(258, n - i);
      while (cand >= 0 && (int64_t)i - cand <= kWindow && chain++ < kMaxChain) {
        if (src[cand + best_len] == src[i + best_len]) {
          size_t l = 0;
          while (l < max_len && src[cand + l] == src[i + l]) l++;
          if ((int)l > best_len) {
            best_len = (int)l;
            best_dist = (int)(i - cand);
            if (l == max_len) break;
          }
        }
        cand = prev[cand];
      }
      prev[i] = head[h];
      head[h] = (int32_t)i;
    }
    if (best_len >= 3) {
      match(bw, best_len, best_dist);
      for (size_t k = 1; k < (size_t)best_len; k++) {
        const size_t p = i + k;
        if (p + 3 <= n) {
          const int h = hash(p);
          prev[p] = head[h];
          head[h] = (int32_t)p;
        }
      }
      i += best_len;
    } else {
      lit(bw, src[i]);
      i++;
    }
  }
  lit(bw, 256);
  bw.flush();
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
  v.push_back((uint8_t)(x >> 24));
  v.push_back((uint8_t)(x >> 16));
  v.push_back((uint8_t)(x >> 8));
  v.push_back((uint8_t)x);
}

void chunk(std::vector<uint8_t>& png, const char* type, const std::vector<uint8_t>& data) {
  put32(png, (uint32_t)data.size());
  const size_t start = png.size();
  png.insert(png.end(), type, type + 4);
  png.insert(png.end(), data.begin(), data.end());
  put32(png, crc32(png.data() + start, png.size() - start));
}

inline uint8_t paeth(int a, int b, int c) {
  const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
  return (uint8_t)((pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c));
}

}  // namespace

bool write_png(const std::string& path, const uint8_t* rgba, int width, int height) {
  if (width <= 0 || height <= 0) return false;
  const size_t stride = (size_t)width * 4;
  std::vector<uint8_t> raw;
  raw.reserve((stride + 1) * height);
  std::vector<uint8_t> cand[5];
  for (auto& c : cand) c.resize(stride);
  for (int y = 0; y < height; y++) {
    const uint8_t* row = rgba + y * stride;
    const uint8_t* up = y ? row - stride : nullptr;
    size_t best = 0;
    uint64_t best_cost = ~0ull;
    for (int f = 0; f < 5; f++) {
      uint64_t cost = 0;
      for (size_t x = 0; x < stride; x++) {
        const int a = x >= 4 ? row[x - 4] : 0, b = up ? up[x] : 0, c = (up && x >= 4) ? up[x - 4] : 0;
        uint8_t v = row[x];
        switch (f) {
          case 1: v = (uint8_t)(v - a); break;
          case 2: v = (uint8_t)(v - b); break;
          case 3: v = (uint8_t)(v - ((a + b) >> 1)); break;
          case 4: v = (uint8_t)(v - paeth(a, b, c)); break;
          default: break;
        }
        cand[f][x] = v;
        cost += (uint64_t)std::abs((int)(int8_t)v);
      }
      if (cost < best_cost) best_cost = cost, best = (size_t)f;
    }
    raw.push_back((uint8_t)best);
    raw.insert(raw.end(), cand[best].begin(), cand[best].end());
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  deflate_fixed(raw.data(), raw.size(), z);
  uint32_t s1 = 1, s2 = 0;
  for (uint8_t b : raw) {
    s1 = (s1 + b) % 65521;
    s2 = (s2 + s1) % 65521;
  }
  put32(z, (s2 << 16) | s1);

  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  std::vector<uint8_t> ihdr;
  put32(ihdr, (uint32_t)width);
  put32(ihdr, (uint32_t)height);
  ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});  // 8 bit, RGBA, deflate, adaptive filter, no interlace
  chunk(png, "IHDR", ihdr);
  chunk(png, "IDAT", z);
  chunk(png, "IEND", {});
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
  std::fclose(f);
  return ok;
}

}  // namespace fzgx::render
