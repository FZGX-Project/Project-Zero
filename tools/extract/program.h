// Recovers the game's main program module.
//
// F-Zero GX ships its main program (REL module id 1, "main.rel") encrypted and compressed in
// files/enemy_line/line__.bin. At boot the stub module fze.sample.rel reads that file, decrypts it
// with a 32-bit linear congruential XOR stream and unpacks it with the Amusement Vision LZ routine
// before linking it. This file implements the same transformation for the extractor.
#pragma once

#include <cstdint>
#include <vector>

namespace fzgx {

// XOR stream used by the USA release (GFZE01): for each big-endian 32-bit word,
// state = state * 0x9B36BB94 + 0x000CD8F3, word ^= state.
inline constexpr uint32_t kLineSeedUSA = 0xAF8910BEu;

void line_decrypt(std::vector<uint8_t>& data, uint32_t seed);

// line__.bin contents -> main.rel. Returns false if the result does not decode.
bool unpack_main_program(std::vector<uint8_t> line_bin, std::vector<uint8_t>& main_rel);

}  // namespace fzgx
