// Read-only access to a GameCube disc image: plain ISO/GCM or CISO (compact ISO).
#pragma once

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace fzgx {

struct DiscFile {
  std::string path;  // "stage/st01.lz", always '/' separated, no leading slash
  uint32_t offset = 0;
  uint32_t size = 0;
};

class DiscImage {
 public:
  // Opens the image and parses the header and file system table. Returns false and sets `error`
  // when the file cannot be read or is not a GameCube disc.
  bool open(const std::string& path, std::string& error);

  bool read(uint64_t offset, void* dst, size_t len);
  std::vector<uint8_t> read_bytes(uint64_t offset, size_t len);

  std::string game_id() const;  // e.g. "GFZE01"
  uint8_t disc_number() const { return header_[6]; }
  uint8_t revision() const { return header_[7]; }
  std::string title() const;

  const std::vector<DiscFile>& files() const { return files_; }
  const DiscFile* find(const std::string& path) const;
  std::vector<uint8_t> read_file(const DiscFile& f);

  // System areas, needed to reconstruct the program.
  std::vector<uint8_t> read_dol();
  std::vector<uint8_t> read_apploader();
  std::vector<uint8_t> boot_header() const { return {header_, header_ + 0x440}; }
  std::vector<uint8_t> bi2() { return read_bytes(0x440, 0x2000); }
  std::vector<uint8_t> fst() const { return fst_; }

 private:
  bool parse_fst(std::string& error);

  std::ifstream file_;
  bool ciso_ = false;
  uint32_t block_size_ = 0;
  std::vector<int64_t> block_offset_;  // CISO: file offset of each disc block, -1 = block not stored
  uint8_t header_[0x440] = {};
  std::vector<uint8_t> fst_;
  std::vector<DiscFile> files_;
};

}  // namespace fzgx
