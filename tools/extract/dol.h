// The GameCube program file format (DOL, the disc's sys/main.dol): its section table, and objects of the program read
// by their console address.
//
// A DOL file starts with a 0x100-byte header of big-endian u32 values:
//   0x00  file offsets of the 7 text sections, then of the 11 data sections (18 entries)
//   0x48  their load addresses in console memory (same order)
//   0x90  their sizes in bytes (same order; 0 = the section is not used)
//   0xD8  the address and the size of the zero-filled .bss, 0xE0 the entry point
// The bytes of a section follow at its file offset; the console copies them to its address at load.
//
// The application reads a few objects of main.dol at start by their console address (src/app/dol_assets.cpp: the
// start-up logo and the sound driver's synthesized waves): the address goes through this table, never a file offset
// written into the code.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fzgx {

struct DolSection {
  uint32_t file_offset = 0;
  uint32_t address = 0;
  uint32_t size = 0;  // 0: not used
};

struct DolHeader {
  static constexpr int kTextSections = 7;
  static constexpr int kDataSections = 11;
  static constexpr int kSections = kTextSections + kDataSections;
  static constexpr size_t kHeaderSize = 0x100;
  DolSection sections[kSections];  // text sections 0..6, then data sections (index 7 + n = "D<n>")
  uint32_t bss_address = 0, bss_size = 0, entry = 0;
};

// Reads the header of a DOL file held in memory. False when the file is shorter than the header or a used section
// lies (partly) past the end of the file.
bool dol_parse_header(const uint8_t* dol, size_t size, DolHeader& out);

// Finds the object of `size` bytes at console address `address` of a DOL file held in memory: on success `*out`
// points at its first byte inside `dol` and the result is true. Refused (false, `*out` untouched) when the header
// cannot be read, when no used section holds the object's first byte, when the object runs past the end of that
// section (into another section or a gap: the console's memory there is not this file's bytes), or past the end of
// the file. `size` 0 is refused too.
bool dol_object(const std::vector<uint8_t>& dol, uint32_t address, uint32_t size, const uint8_t** out);
// The same for a file of `dol_size` bytes at `dol`.
bool dol_object(const uint8_t* dol, size_t dol_size, uint32_t address, uint32_t size, const uint8_t** out);

}  // namespace fzgx
