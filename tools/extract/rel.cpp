// The REL module format: the section table and windows of a section (rel.h).
#include "rel.h"

#include "bytes.h"

namespace fzgx {

namespace {

constexpr size_t kHeaderNeeded = 0x14;  // up to the section table's offset
constexpr size_t kEntrySize = 8;

}  // namespace

bool rel_section(const uint8_t* rel, size_t rel_size, int index, RelSection& out) {
  if (rel == nullptr || rel_size < kHeaderNeeded || index < 0) return false;
  const uint32_t count = read_be32(rel + 0x0C);
  const uint32_t table = read_be32(rel + 0x10);
  // (64-bit sums: a damaged header must not wrap around)
  if ((uint64_t)index >= count || (uint64_t)table + (uint64_t)count * kEntrySize > rel_size) return false;
  const uint8_t* entry = rel + table + (size_t)index * kEntrySize;
  RelSection s;
  const uint32_t word = read_be32(entry);
  s.executable = (word & 1u) != 0;
  s.file_offset = word & ~1u;
  s.size = read_be32(entry + 4);
  if (s.file_offset != 0 && (uint64_t)s.file_offset + s.size > rel_size) return false;
  out = s;
  return true;
}

bool rel_window(const uint8_t* rel, size_t rel_size, int index, uint32_t offset, uint32_t size, const uint8_t** out) {
  RelSection s;
  if (size == 0 || !rel_section(rel, rel_size, index, s) || s.file_offset == 0) return false;
  // inside the section (and so inside the file: rel_section checked the section)
  if ((uint64_t)offset + size > s.size) return false;
  *out = rel + s.file_offset + offset;
  return true;
}

}  // namespace fzgx
