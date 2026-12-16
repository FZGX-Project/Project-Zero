// The long texts of three menu modules, read from the player's data folder at start (never part of the program): the
// pilots' biographies with each machine's engine and maker (fze.profile.rel), the story chapters' titles, synopses and
// mission texts (fze.story.rel) and the reporter's lines with the news headlines of the interview (fze.interview.rel).
//
// Each is one window of its module's .data section (REL section 5), given by its offset in that section, its size and
// the SHA-1 of its bytes. The extractor writes the three files unchanged (and checks each against known_hashes.inc),
// so every data folder has them. A data folder whose files are missing or whose windows have other bytes is not ready
// (data_folder_is_valid, extract.h): the program then extracts the disc again, as at the first start.
// src/app/disc_texts.cpp copies the windows into the game's buffers (src/game/dol/disc_texts.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fzgx {

struct TextWindow {
  const char* name;  // what it holds (for messages)
  const char* path;  // in the data folder
  int section;       // the REL section
  uint32_t offset;   // in that section
  uint32_t size;
  const char* sha1;  // of the window's bytes, 40 lowercase hex digits
};

inline constexpr int kTextWindowProfile = 0;
inline constexpr int kTextWindowStory = 1;
inline constexpr int kTextWindowInterview = 2;
inline constexpr int kTextWindowCount = 3;
// In the order above.
extern const TextWindow kTextWindows[kTextWindowCount];

// Takes the window `w` out of a REL file held in memory: its bytes go to `out` (resized to w.size). False (and `why`
// says why; `out` untouched) when the section table cannot be read, the window does not lie inside its section, or its
// SHA-1 differs.
bool text_window_from(const std::vector<uint8_t>& rel, const TextWindow& w, std::vector<uint8_t>& out,
                      std::string& why);
// Reads <dir>/<w.path> and takes the window (text_window_from); a missing file is refused too.
bool read_text_window(const std::string& dir, const TextWindow& w, std::vector<uint8_t>& out, std::string& why);

// True when every window of `dir` is there with its SHA-1. Each file's answer is kept in memory (never written
// anywhere) with the file's path, size and time of last change, and is reused while those stay the same: asking
// again is cheap (the launcher asks whenever it shows the data folder).
bool text_windows_valid(const std::string& dir);

}  // namespace fzgx
