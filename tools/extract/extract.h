// Turns the user's F-Zero GX disc image into the local data folder the game runs from.
//
// Output layout (nothing of it is ever part of the repository):
//   <out>/sys/main.dol, apploader.img, boot.bin, bi2.bin, fst.bin   system areas, unchanged
//   <out>/sys/main.rel                                                 main program, decrypted + unpacked
//   <out>/files/...                                                    every disc file, unchanged
//   <out>/manifest.txt                                                 "sha1 size path" per output file
//   <out>/fzgx-data.txt                                                marker: game id, revision, layout version
#pragma once

#include <functional>
#include <string>

namespace fzgx {

inline constexpr int kDataLayoutVersion = 1;

struct ExtractOptions {
  std::string disc_path;
  std::string out_dir;
  bool verify_only = false;  // check the disc, write nothing
  std::function<void(const std::string&)> log;  // progress messages (may be empty)
  // Progress of the files written: called after each one with the count done and the total (may be empty).
  std::function<void(size_t done, size_t total)> progress;
};

// What a disc image is, from its header (fast: the files are neither read nor checked).
struct DiscInfo {
  std::string game_id;  // e.g. "GFZE01"
  std::string title;    // the title in the header
  int disc_number = 0;
  int revision = 0;
  bool supported = false;  // F-Zero GX USA (GFZE01, disc 0, revision 0); extract_game_data checks its program too
};
// Returns false with `error` set if the file cannot be read or is no GameCube disc image.
bool identify_disc(const std::string& disc_path, DiscInfo& info, std::string& error);

// Returns false with `error` set if the disc is not a supported F-Zero GX image or writing fails.
bool extract_game_data(const ExtractOptions& opt, std::string& error);

// True if `dir` holds a complete data folder written by a compatible extractor, with the long texts the program reads
// from it at start (text_windows.h: the three menu modules' files there, their windows with the right bytes). False
// sends the program to its first-start path: it extracts the disc again (the saves are elsewhere and not touched).
bool data_folder_is_valid(const std::string& dir);

}  // namespace fzgx
