// The DOL program file format: the section table and objects by console address (dol.h).
#include "dol.h"

#include "bytes.h"

namespace fzgx {

bool dol_parse_header(const uint8_t* dol, size_t size, DolHeader& out) {
  if (dol == nullptr || size < DolHeader::kHeaderSize) return false;
  DolHeader h;
  for (int i = 0; i < DolHeader::kSections; i++) {
    DolSection& s = h.sections[i];
    s.file_offset = read_be32(dol + 0x00 + 4 * i);
    s.address = read_be32(dol + 0x48 + 4 * i);
    s.size = read_be32(dol + 0x90 + 4 * i);
    // (64-bit sums: a damaged header must not wrap around)
    if (s.size != 0 && (uint64_t)s.file_offset + s.size > size) return false;
  }
  h.bss_address = read_be32(dol + 0xD8);
  h.bss_size = read_be32(dol + 0xDC);
  h.entry = read_be32(dol + 0xE0);
  out = h;
  return true;
}

bool dol_object(const uint8_t* dol, size_t dol_size, uint32_t address, uint32_t size, const uint8_t** out) {
  DolHeader h;
  if (size == 0 || !dol_parse_header(dol, dol_size, h)) return false;
  for (const DolSection& s : h.sections) {
    if (s.size == 0 || address < s.address || (uint64_t)address >= (uint64_t)s.address + s.size) continue;
    // the section that holds the first byte must hold the last one too
    // (inside the file then: dol_parse_header checked that every used section is)
    const uint64_t offset_in_section = address - s.address;
    if (offset_in_section + size > s.size) return false;
    *out = dol + s.file_offset + offset_in_section;
    return true;
  }
  return false;
}

bool dol_object(const std::vector<uint8_t>& dol, uint32_t address, uint32_t size, const uint8_t** out) {
  return dol_object(dol.data(), dol.size(), address, size, out);
}

}  // namespace fzgx
