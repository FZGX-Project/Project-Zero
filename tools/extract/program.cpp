#include "program.h"

#include "avlz.h"
#include "bytes.h"

namespace fzgx {

void line_decrypt(std::vector<uint8_t>& data, uint32_t seed) {
  // The original reads the file in 32-byte DVD units and decrypts whole words, so pad first.
  data.resize((data.size() + 31) & ~size_t{31}, 0);
  uint32_t state = seed;
  for (size_t i = 0; i < data.size(); i += 4) {
    state = state * 0x9B36BB94u + 0x000CD8F3u;
    write_be32(&data[i], read_be32(&data[i]) ^ state);
  }
}

bool unpack_main_program(std::vector<uint8_t> line_bin, std::vector<uint8_t>& main_rel) {
  line_decrypt(line_bin, kLineSeedUSA);
  if (!avlz_decompress(line_bin.data(), line_bin.size(), main_rel)) return false;
  // Sanity check: a REL header for module id 1.
  return main_rel.size() > 0x40 && read_be32(main_rel.data()) == 1;
}

}  // namespace fzgx
