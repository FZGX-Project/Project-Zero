// Amusement Vision LZ (".lz" files and the packed main program).
//
// Layout: u32 little-endian payload size (bytes after this 8-byte header), u32 little-endian
// decompressed size, then classic LZSS: a flag byte per 8 items (bit set = literal byte, clear =
// 2-byte back reference into a 4096-byte ring buffer that starts zeroed with the write position at
// 0xFEE; offset = b0 | (b1 & 0xF0) << 4, length = (b1 & 0x0F) + 3).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fzgx {

// Returns false when the header is invalid or the data does not decode to the declared size.
bool avlz_decompress(const uint8_t* src, size_t src_len, std::vector<uint8_t>& out);

}  // namespace fzgx
