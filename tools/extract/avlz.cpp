#include "avlz.h"

#include "bytes.h"

namespace fzgx {

bool avlz_decompress(const uint8_t* src, size_t src_len, std::vector<uint8_t>& out) {
  if (src_len < 8) return false;
  const size_t payload = read_le32(src);
  const size_t size = read_le32(src + 4);
  if (payload == 0 || size == 0 || payload > src_len - 8) return false;

  constexpr size_t kRing = 4096;
  uint8_t ring[kRing] = {};
  size_t r = kRing - 18;  // 0xFEE
  out.clear();
  out.reserve(size);

  const uint8_t* p = src + 8;
  const uint8_t* const end = p + payload;
  unsigned flags = 0;
  while (true) {
    flags >>= 1;
    if (!(flags & 0x100)) {  // all 8 flag bits used: fetch the next flag byte
      if (p >= end) break;
      flags = *p++ | 0xFF00u;
    }
    if (flags & 1) {
      if (p >= end) break;
      const uint8_t c = *p++;
      out.push_back(c);
      ring[r] = c;
      r = (r + 1) & (kRing - 1);
    } else {
      if (end - p < 2) break;
      const unsigned b0 = p[0], b1 = p[1];
      p += 2;
      const size_t from = b0 | ((b1 & 0xF0u) << 4);
      const size_t len = (b1 & 0x0Fu) + 3;
      for (size_t k = 0; k < len; k++) {
        const uint8_t c = ring[(from + k) & (kRing - 1)];
        out.push_back(c);
        ring[r] = c;
        r = (r + 1) & (kRing - 1);
      }
    }
  }
  if (out.size() < size) return false;
  out.resize(size);
  return true;
}

}  // namespace fzgx
