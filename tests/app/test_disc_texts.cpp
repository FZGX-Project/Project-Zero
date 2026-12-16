// The long texts the application reads from the player's data folder (src/app/disc_texts.h, tools/extract/rel.h,
// tools/extract/text_windows.h; ctests app_disc_texts and app_disc_texts_data).
//
// test_disc_texts made-up <scratch>   (app_disc_texts: no disc bytes, always runs)
//   Made-up REL files: the section table read back (offsets, sizes, the executable bit), windows found inside a
//   section and refused across its end, past the end of the file, in a section with no bytes (.bss), in a section the
//   table does not have, with size 0, with a damaged header or table; a window whose bytes have another SHA-1 and a
//   missing file refused by the text windows. A made-up data folder (the marker, sys/main.rel and made-up module files
//   with other bytes, or without them) is not ready (data_folder_is_valid). Loading from it fails and the game's three
//   buffers stay zero; the buffers have the windows' sizes.
// test_disc_texts data <scratch>      (app_disc_texts_data: needs FZGX_DATA, else exit code 77 = skipped)
//   The data folder is ready; each window lies in its file's section 5 and has its SHA-1; loading copies exactly those
//   bytes into the game's buffers. Copies of the data folder's three files in a folder of the scratch: ready; one
//   byte of a window changed (the file's time moved on): not ready, and ready again with the right bytes back (the
//   remembered answers follow the file); one file missing: not ready.
// Only offsets, sizes and hashes are written here, never disc bytes.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bytes.h"
#include "disc_texts.h"
#include "dol/disc_texts.h"
#include "extract.h"
#include "profile/profile.h"
#include "rel.h"
#include "sha1.h"
#include "text_windows.h"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                                                 \
    }                                                                               \
  } while (0)

void write_file(const fs::path& path, const std::vector<uint8_t>& bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
}

std::vector<uint8_t> read_file(const fs::path& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// Moves the file's time of last change on (the remembered answers are kept per path, size and time).
void touch_later(const fs::path& path, int seconds) {
  std::error_code ec;
  const fs::file_time_type t = fs::last_write_time(path, ec);
  if (!ec) fs::last_write_time(path, t + std::chrono::seconds(seconds), ec);
}

// A made-up REL: `count` sections, the table at 0x40, the sections' bytes after it; `sections` = {index, size,
// executable}; a section of size 0 or marked bss has file offset 0. Each section's bytes are its index * 16 + i.
struct MadeSection {
  int index;
  uint32_t size;
  bool executable;
  bool bss;
};
std::vector<uint8_t> make_rel(uint32_t count, const std::vector<MadeSection>& sections, uint32_t* offsets = nullptr) {
  const uint32_t table = 0x40;
  uint32_t at = table + count * 8;
  std::vector<uint8_t> r(at, 0);
  fzgx::write_be32(&r[0x0C], count);
  fzgx::write_be32(&r[0x10], table);
  for (const MadeSection& s : sections) {
    uint32_t offset = 0;
    if (!s.bss && s.size != 0) {
      offset = at;
      r.resize(at + s.size);
      for (uint32_t i = 0; i < s.size; i++) r[at + i] = (uint8_t)(s.index * 16 + i);
      at += s.size;
    }
    if (offsets) offsets[s.index] = offset;
    fzgx::write_be32(&r[table + 8 * s.index], offset | (s.executable ? 1u : 0u));
    fzgx::write_be32(&r[table + 8 * s.index + 4], s.size);
  }
  return r;
}

void test_made_up_rel() {
  uint32_t offsets[7] = {};
  const std::vector<uint8_t> rel =
      make_rel(7, {{1, 0x20, true, false}, {5, 0x40, false, false}, {6, 0x30, false, true}}, offsets);
  fzgx::RelSection s;
  CHECK(fzgx::rel_section(rel.data(), rel.size(), 1, s) && s.executable && s.file_offset == offsets[1] &&
        s.size == 0x20);
  CHECK(fzgx::rel_section(rel.data(), rel.size(), 5, s) && !s.executable && s.file_offset == offsets[5] &&
        s.size == 0x40);
  CHECK(fzgx::rel_section(rel.data(), rel.size(), 6, s) && s.file_offset == 0 && s.size == 0x30);  // .bss
  CHECK(!fzgx::rel_section(rel.data(), rel.size(), 7, s));                                         // no such section
  CHECK(!fzgx::rel_section(rel.data(), rel.size(), -1, s));
  const uint8_t* p = nullptr;
  CHECK(fzgx::rel_window(rel.data(), rel.size(), 5, 0x10, 0x30, &p) && p == rel.data() + offsets[5] + 0x10 &&
        p[0] == 5 * 16 + 0x10);
  CHECK(fzgx::rel_window(rel.data(), rel.size(), 5, 0, 0x40, &p));
  const uint8_t* untouched = nullptr;
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 5, 0x10, 0x31, &untouched) && untouched == nullptr);  // across
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 5, 0x40, 1, &untouched));        // past the section's end
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 5, 0xFFFFFFF0u, 0x20, &untouched));  // (no wrap-around)
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 5, 0, 0, &untouched));           // size 0
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 6, 0, 4, &untouched));           // .bss: no bytes in the file
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 0, 0, 4, &untouched));           // an empty section
  CHECK(!fzgx::rel_window(rel.data(), rel.size(), 9, 0, 4, &untouched));           // no such section
  CHECK(untouched == nullptr);
  // damaged files: shorter than the header, the table past the end, a section past the end of the file
  CHECK(!fzgx::rel_section(rel.data(), 0x10, 1, s));
  CHECK(!fzgx::rel_section(rel.data(), 0x40 + 7 * 8 - 1, 1, s));
  CHECK(!fzgx::rel_window(rel.data(), offsets[5] + 0x3F, 5, 0, 4, &untouched));
  std::vector<uint8_t> bad = rel;
  fzgx::write_be32(&bad[0x0C], 0x20000000u);  // a count that runs the table far past the end
  CHECK(!fzgx::rel_section(bad.data(), bad.size(), 1, s));
  CHECK(!fzgx::rel_section(nullptr, 0, 1, s));
}

// A made-up module file for window `w`: section 5 large enough for the window, other bytes than the disc's.
std::vector<uint8_t> made_up_module(const fzgx::TextWindow& w) {
  return make_rel(7, {{1, 0x20, true, false}, {w.section, w.offset + w.size + 0x10, false, false}});
}

void test_text_windows_made_up(const fs::path& scratch) {
  // the table: three windows of section 5, in the order the game's buffers have
  CHECK(fzgx::kTextWindowCount == 3);
  for (int i = 0; i < fzgx::kTextWindowCount; i++) {
    const fzgx::TextWindow& w = fzgx::kTextWindows[i];
    CHECK(w.section == 5 && w.size != 0 && std::strlen(w.sha1) == 40);
    CHECK(disc_texts_game_size(i) == w.size);
  }
  CHECK(disc_texts_game_size(3) == 0 && disc_texts_game_size(-1) == 0);
  CHECK(fzgx::kTextWindows[fzgx::kTextWindowProfile].size == sizeof(ProfileTextData));
  CHECK(fzgx::kTextWindows[fzgx::kTextWindowStory].size == DISC_TEXTS_STORY_SIZE &&
        fzgx::kTextWindows[fzgx::kTextWindowStory].offset == DISC_TEXTS_STORY_START);
  CHECK(fzgx::kTextWindows[fzgx::kTextWindowInterview].size == DISC_TEXTS_INTERVIEW_SIZE &&
        fzgx::kTextWindows[fzgx::kTextWindowInterview].offset == DISC_TEXTS_INTERVIEW_START);

  // a window with other bytes, one outside its section: refused, `out` untouched
  const fzgx::TextWindow& story = fzgx::kTextWindows[fzgx::kTextWindowStory];
  std::vector<uint8_t> out = {1, 2, 3};
  std::string why;
  CHECK(!fzgx::text_window_from(made_up_module(story), story, out, why) && why.find("differ") != std::string::npos);
  const std::vector<uint8_t> short_module =
      make_rel(7, {{story.section, story.offset + story.size - 1, false, false}});
  CHECK(!fzgx::text_window_from(short_module, story, out, why) && why.find("no section") != std::string::npos);
  CHECK(out.size() == 3);

  // a data folder with the marker and sys/main.rel but none of the three files: not ready; with made-up files: not
  // ready either (their windows have other bytes)
  const std::string marker = "game GFZE01\nrevision 0\nlayout " + std::to_string(fzgx::kDataLayoutVersion) + "\n";
  const fs::path none = scratch / "no_texts";
  write_file(none / "fzgx-data.txt", std::vector<uint8_t>(marker.begin(), marker.end()));
  write_file(none / "sys" / "main.rel", {0});
  CHECK(!fzgx::text_windows_valid(none.string()));
  CHECK(!fzgx::data_folder_is_valid(none.string()));
  CHECK(!fzgx::read_text_window(none.string(), story, out, why) && why.find("no ") == 0);
  const fs::path made = scratch / "made_up_texts";
  write_file(made / "fzgx-data.txt", std::vector<uint8_t>(marker.begin(), marker.end()));
  write_file(made / "sys" / "main.rel", {0});
  for (const fzgx::TextWindow& w : fzgx::kTextWindows) write_file(made / w.path, made_up_module(w));
  CHECK(!fzgx::text_windows_valid(made.string()));
  CHECK(!fzgx::data_folder_is_valid(made.string()));

  // loading from either fails, nothing is copied: the game's buffers stay zero
  CHECK(!fzgx::app::disc_texts::load(none.string(), why) && !why.empty());
  CHECK(!fzgx::app::disc_texts::load(made.string(), why) && !why.empty());
  const auto all_zero = [](const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; i++)
      if (b[i] != 0) return false;
    return true;
  };
  CHECK(all_zero(&g_disc_texts_profile, sizeof g_disc_texts_profile));
  CHECK(all_zero(g_disc_texts_story, sizeof g_disc_texts_story));
  CHECK(all_zero(g_disc_texts_interview, sizeof g_disc_texts_interview));
}

void test_data(const std::string& data, const fs::path& scratch) {
  CHECK(fzgx::data_folder_is_valid(data));
  CHECK(fzgx::text_windows_valid(data));
  std::vector<uint8_t> windows[fzgx::kTextWindowCount];
  std::vector<uint8_t> files[fzgx::kTextWindowCount];
  for (int i = 0; i < fzgx::kTextWindowCount; i++) {
    const fzgx::TextWindow& w = fzgx::kTextWindows[i];
    files[i] = read_file(fs::path(data) / w.path);
    std::string why;
    CHECK(fzgx::read_text_window(data, w, windows[i], why));
    CHECK(windows[i].size() == w.size && fzgx::sha1_hex(windows[i].data(), windows[i].size()) == w.sha1);
    // the window is the bytes at its offset in section 5, as the file's section table gives it
    fzgx::RelSection s;
    CHECK(fzgx::rel_section(files[i].data(), files[i].size(), w.section, s) && !s.executable && s.file_offset != 0);
    CHECK((uint64_t)w.offset + w.size <= s.size &&
          std::memcmp(files[i].data() + s.file_offset + w.offset, windows[i].data(), w.size) == 0);
  }
  std::string why;
  CHECK(fzgx::app::disc_texts::load(data, why));
  CHECK(std::memcmp(&g_disc_texts_profile, windows[0].data(), windows[0].size()) == 0);
  CHECK(std::memcmp(g_disc_texts_story, windows[1].data(), windows[1].size()) == 0);
  CHECK(std::memcmp(g_disc_texts_interview, windows[2].data(), windows[2].size()) == 0);

  // copies of the three files in a made-up data folder: ready
  const std::string marker = "game GFZE01\nrevision 0\nlayout " + std::to_string(fzgx::kDataLayoutVersion) + "\n";
  const fs::path copy = scratch / "data_copy";
  write_file(copy / "fzgx-data.txt", std::vector<uint8_t>(marker.begin(), marker.end()));
  write_file(copy / "sys" / "main.rel", {0});
  for (int i = 0; i < fzgx::kTextWindowCount; i++) write_file(copy / fzgx::kTextWindows[i].path, files[i]);
  CHECK(fzgx::data_folder_is_valid(copy.string()));
  // one byte of the interview's window changed: not ready; the right bytes back: ready again
  const fzgx::TextWindow& iw = fzgx::kTextWindows[fzgx::kTextWindowInterview];
  fzgx::RelSection s;
  CHECK(fzgx::rel_section(files[2].data(), files[2].size(), iw.section, s));
  std::vector<uint8_t> changed = files[2];
  changed[s.file_offset + iw.offset + iw.size / 2] ^= 0x01;
  write_file(copy / iw.path, changed);
  touch_later(copy / iw.path, 10);
  CHECK(!fzgx::data_folder_is_valid(copy.string()));
  write_file(copy / iw.path, files[2]);
  touch_later(copy / iw.path, 20);
  CHECK(fzgx::data_folder_is_valid(copy.string()));
  // one file missing (a folder with the other two): not ready
  const fs::path missing = scratch / "data_copy_missing";
  write_file(missing / "fzgx-data.txt", std::vector<uint8_t>(marker.begin(), marker.end()));
  write_file(missing / "sys" / "main.rel", {0});
  write_file(missing / fzgx::kTextWindows[0].path, files[0]);
  write_file(missing / fzgx::kTextWindows[2].path, files[2]);
  CHECK(!fzgx::data_folder_is_valid(missing.string()));
}

}  // namespace

int main(int argc, char** argv) {
  const std::string mode = argc > 1 ? argv[1] : "made-up";
  const fs::path scratch = argc > 2 ? fs::path(argv[2]) : fs::path("disc_texts_scratch");
  int result = 0;
  if (mode == "made-up") {
    test_made_up_rel();
    test_text_windows_made_up(scratch / "made_up");
  } else if (mode == "data") {
    const char* data = std::getenv("FZGX_DATA");
    if (data != nullptr && *data != 0 && fs::exists(fs::path(data) / "fzgx-data.txt")) {
      test_data(data, scratch / "data");
    } else {
      std::printf("FZGX_DATA not set to a data folder: skipped\n");
      result = 77;
    }
  } else {
    std::fprintf(stderr, "usage: test_disc_texts made-up|data [scratch folder]\n");
    return 2;
  }
  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  if (result == 0) std::printf("all disc texts tests passed (%s)\n", mode.c_str());
  return result;
}
