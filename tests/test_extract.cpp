// Unit tests for the extractor building blocks (no game data needed). Writes only into the scratch folder given as the
// first argument (default: extract_scratch in the current folder).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "avlz.h"
#include "extract.h"
#include "program.h"
#include "sha1.h"
#include "text_windows.h"

static int failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                      \
    }                                                                  \
  } while (0)

static void test_sha1() {
  CHECK(fzgx::sha1_hex("", 0) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  CHECK(fzgx::sha1_hex("abc", 3) == "a9993e364706816aba3e25717850c26c9cd0d89d");
  const char* two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  CHECK(fzgx::sha1_hex(two_blocks, std::strlen(two_blocks)) == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
}

static void test_avlz() {
  // "abcabcabcX": 3 literals, a back reference (ring position 0xFEE, length 6), 1 literal.
  // flag byte: bits (LSB first) 1,1,1,0,1 = 0x17
  const std::vector<uint8_t> payload = {0x17, 'a', 'b', 'c', 0xEE, 0xF3, 'X'};
  std::vector<uint8_t> src = {(uint8_t)payload.size(), 0, 0, 0, 10, 0, 0, 0};
  src.insert(src.end(), payload.begin(), payload.end());
  std::vector<uint8_t> out;
  CHECK(fzgx::avlz_decompress(src.data(), src.size(), out));
  CHECK(std::string(out.begin(), out.end()) == "abcabcabcX");
  // Truncated input must fail, not overrun.
  CHECK(!fzgx::avlz_decompress(src.data(), 9, out));
}

static void test_line_crypt_is_involution() {
  std::vector<uint8_t> data(64);
  for (size_t i = 0; i < data.size(); i++) data[i] = (uint8_t)(i * 7);
  const std::vector<uint8_t> orig = data;
  fzgx::line_decrypt(data, fzgx::kLineSeedUSA);
  CHECK(data != orig);
  fzgx::line_decrypt(data, fzgx::kLineSeedUSA);
  CHECK(data == orig);
}

// A data folder is ready only with the long texts' module files (text_windows.h): the marker and sys/main.rel alone
// are not enough, and neither is a folder with the files of only two of the three modules (here made-up files: a
// folder with all three made-up files is not ready either, their windows have other bytes).
static void test_data_folder_needs_texts(const std::filesystem::path& scratch) {
  namespace fs = std::filesystem;
  const auto write = [](const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
  };
  const std::string marker = "game GFZE01\nrevision 0\nlayout " + std::to_string(fzgx::kDataLayoutVersion) + "\n";
  const fs::path folder = scratch / "no_texts";
  write(folder / "fzgx-data.txt", marker);
  write(folder / "sys" / "main.rel", "x");
  CHECK(!fzgx::data_folder_is_valid(folder.string()));
  const fs::path two = scratch / "two_texts";
  write(two / "fzgx-data.txt", marker);
  write(two / "sys" / "main.rel", "x");
  write(two / fzgx::kTextWindows[0].path, "x");
  write(two / fzgx::kTextWindows[1].path, "x");
  CHECK(!fzgx::data_folder_is_valid(two.string()));
  write(two / fzgx::kTextWindows[2].path, "x");
  CHECK(!fzgx::data_folder_is_valid(two.string()));
  CHECK(!fzgx::data_folder_is_valid((scratch / "no_such_folder").string()));
}

int main(int argc, char** argv) {
  test_sha1();
  test_avlz();
  test_line_crypt_is_involution();
  test_data_folder_needs_texts(argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path("extract_scratch"));
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all extractor tests passed\n");
  return 0;
}
