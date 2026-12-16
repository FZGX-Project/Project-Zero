#include "disc.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>

#include "bytes.h"

namespace fzgx {

namespace {
constexpr uint32_t kDiscMagic = 0xC2339F3Du;   // at 0x1C of every GameCube disc
constexpr size_t kCisoHeaderSize = 0x8000;      // "CISO", block size, then one map byte per block
}  // namespace

bool DiscImage::open(const std::string& path, std::string& error) {
  file_.open(path, std::ios::binary);
  if (!file_) {
    error = "cannot open " + path;
    return false;
  }
  uint8_t head[8] = {};
  file_.read(reinterpret_cast<char*>(head), sizeof head);
  if (!file_) {
    error = "file is too small to be a disc image";
    return false;
  }
  if (std::memcmp(head, "CISO", 4) == 0) {
    ciso_ = true;
    block_size_ = read_le32(head + 4);
    if (block_size_ == 0 || block_size_ > (64u << 20)) {
      error = "invalid CISO block size";
      return false;
    }
    std::vector<uint8_t> map(kCisoHeaderSize - 8);
    file_.read(reinterpret_cast<char*>(map.data()), (std::streamsize)map.size());
    if (!file_) {
      error = "truncated CISO header";
      return false;
    }
    int64_t pos = kCisoHeaderSize;
    block_offset_.assign(map.size(), -1);
    for (size_t i = 0; i < map.size(); i++) {
      if (map[i]) {
        block_offset_[i] = pos;
        pos += block_size_;
      }
    }
  }
  if (!read(0, header_, sizeof header_)) {
    error = "cannot read the disc header";
    return false;
  }
  if (read_be32(header_ + 0x1C) != kDiscMagic) {
    error = "not a GameCube disc image";
    return false;
  }
  return parse_fst(error);
}

bool DiscImage::read(uint64_t offset, void* dst, size_t len) {
  uint8_t* out = static_cast<uint8_t*>(dst);
  if (!ciso_) {
    file_.clear();
    file_.seekg((std::streamoff)offset);
    file_.read(reinterpret_cast<char*>(out), (std::streamsize)len);
    const size_t got = (size_t)file_.gcount();
    if (got < len) std::memset(out + got, 0, len - got);
    return got == len;
  }
  while (len > 0) {
    const uint64_t block = offset / block_size_;
    const uint64_t in_block = offset % block_size_;
    const size_t n = (size_t)std::min<uint64_t>(len, block_size_ - in_block);
    if (block >= block_offset_.size() || block_offset_[block] < 0) {
      std::memset(out, 0, n);  // blocks that are not stored are all zero
    } else {
      file_.clear();
      file_.seekg((std::streamoff)(block_offset_[block] + (int64_t)in_block));
      file_.read(reinterpret_cast<char*>(out), (std::streamsize)n);
      if ((size_t)file_.gcount() != n) return false;
    }
    out += n;
    offset += n;
    len -= n;
  }
  return true;
}

std::vector<uint8_t> DiscImage::read_bytes(uint64_t offset, size_t len) {
  std::vector<uint8_t> v(len);
  read(offset, v.data(), len);
  return v;
}

std::string DiscImage::game_id() const { return std::string(reinterpret_cast<const char*>(header_), 6); }

std::string DiscImage::title() const {
  const char* t = reinterpret_cast<const char*>(header_ + 0x20);
  return std::string(t, strnlen(t, 0x3E0));
}

bool DiscImage::parse_fst(std::string& error) {
  const uint32_t fst_offset = read_be32(header_ + 0x424);
  const uint32_t fst_size = read_be32(header_ + 0x428);
  if (fst_size < 12 || fst_size > (16u << 20)) {
    error = "invalid file system table";
    return false;
  }
  fst_ = read_bytes(fst_offset, fst_size);
  const uint32_t count = read_be32(&fst_[8]);  // root entry: number of entries
  if ((uint64_t)count * 12 > fst_.size()) {
    error = "file system table is truncated";
    return false;
  }
  const size_t names = (size_t)count * 12;
  auto name_of = [&](uint32_t i) {
    const size_t at = names + (read_be32(&fst_[i * 12]) & 0xFFFFFF);
    std::string s;
    for (size_t p = at; p < fst_.size() && fst_[p]; p++) s += (char)fst_[p];
    return s;
  };

  // Entries are stored depth-first; a directory's "size" field is the index one past its last child.
  std::function<void(uint32_t, uint32_t, const std::string&)> walk = [&](uint32_t first, uint32_t end,
                                                                          const std::string& prefix) {
    uint32_t i = first;
    while (i < end) {
      const uint8_t* e = &fst_[i * 12];
      const std::string name = prefix + name_of(i);
      if (e[0]) {
        const uint32_t next = std::min(read_be32(e + 8), count);
        walk(i + 1, next, name + "/");
        i = std::max(next, i + 1);
      } else {
        files_.push_back({name, read_be32(e + 4), read_be32(e + 8)});
        i++;
      }
    }
  };
  walk(1, count, "");
  return true;
}

const DiscFile* DiscImage::find(const std::string& path) const {
  for (const DiscFile& f : files_)
    if (f.path.size() == path.size() &&
        std::equal(f.path.begin(), f.path.end(), path.begin(),
                   [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
      return &f;
  return nullptr;
}

std::vector<uint8_t> DiscImage::read_file(const DiscFile& f) { return read_bytes(f.offset, f.size); }

std::vector<uint8_t> DiscImage::read_dol() {
  const uint32_t dol_offset = read_be32(header_ + 0x420);
  uint8_t h[0x100];
  read(dol_offset, h, sizeof h);
  uint32_t end = 0x100;
  for (int i = 0; i < 18; i++) {  // 7 text + 11 data sections: file offsets at 0x00, sizes at 0x90
    const uint32_t off = read_be32(h + i * 4), size = read_be32(h + 0x90 + i * 4);
    if (size) end = std::max(end, off + size);
  }
  return read_bytes(dol_offset, end);
}

std::vector<uint8_t> DiscImage::read_apploader() {
  uint8_t h[0x20];
  read(0x2440, h, sizeof h);
  const uint32_t size = 0x20 + read_be32(h + 0x14) + read_be32(h + 0x18);  // header + code + trailer
  return read_bytes(0x2440, size);
}

}  // namespace fzgx
