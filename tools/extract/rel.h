// The GameCube relocatable module format (REL, the disc's files/*.rel: main.rel and the menu modules): its section
// table, and a window of a section read by its offset in that section.
//
// A REL file starts with a header of big-endian u32 values; the two this reader needs:
//   0x0C  the number of sections
//   0x10  the file offset of the section table
// The section table has one 8-byte entry per section: the section's file offset (bit 0 set: an executable section;
// 0: the section has no bytes in the file, e.g. .bss) and its size in bytes. The bytes of a section follow at its file
// offset.
//
// The application reads the long texts of three menu modules from their REL files at start (text_windows.h,
// src/app/disc_texts.cpp): a window goes through this table, never a file offset written into the code.
#pragma once

#include <cstddef>
#include <cstdint>

namespace fzgx {

struct RelSection {
  uint32_t file_offset = 0;  // bit 0 (executable) cleared; 0: no bytes in the file
  uint32_t size = 0;
  bool executable = false;
};

// Reads entry `index` of the section table of a REL file held in memory. False when the file is shorter than the
// header, the table lies (partly) past the end of the file, `index` is not a section of it, or the section's bytes
// lie (partly) past the end of the file.
bool rel_section(const uint8_t* rel, size_t rel_size, int index, RelSection& out);

// Finds `size` bytes at `offset` inside section `index`: on success `*out` points at the first byte inside `rel` and
// the result is true. Refused (false, `*out` untouched) when the section cannot be read (rel_section), has no bytes in
// the file, or the window runs past the end of the section; `size` 0 is refused too.
bool rel_window(const uint8_t* rel, size_t rel_size, int index, uint32_t offset, uint32_t size, const uint8_t** out);

}  // namespace fzgx
