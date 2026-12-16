// SHA-1, used to verify that the user's disc and the files derived from it are the expected ones.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace fzgx {

class Sha1 {
 public:
  Sha1();
  void update(const void* data, size_t len);
  // Finishes the hash and returns it as 40 lowercase hex digits. The object must not be reused.
  std::string hex_digest();

 private:
  void block(const uint8_t* p);
  uint32_t h_[5];
  uint8_t buf_[64];
  size_t buf_len_ = 0;
  uint64_t total_ = 0;
};

std::string sha1_hex(const void* data, size_t len);

}  // namespace fzgx
