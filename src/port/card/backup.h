// Rotating backups of the files of the card folders (docs/INPUT_AND_SAVES.md, "Backups and recovery").
//
// A store is one folder per card folder (<save_dir>/backups/<card folder>); in it, every file of the card that had
// earlier versions has a folder of its own, named like the file, holding its last versions as
//   <seq>-<hash>.<ext>     seq = 6+ decimal digits (higher = newer), hash = 16 hex digits of the content
// (FNV-1a 64 of the bytes from `content_offset` on: for a .gci file the data after the directory entry, so that a
// version is "the same" when only its time stamp differs). Each version file is a complete copy (a .gci version
// can be copied back into the card folder as it is). Versions are only removed by rotation.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fzgx::port::card::backup {

constexpr int kDefaultCount = 3;  // memcard.ini backup_count
constexpr int kMaxCount = 100;

struct Version {
  uint64_t seq = 0;
  uint64_t hash = 0;
  std::filesystem::path path;
};

// Versions kept per file (0: no new versions are made; existing ones stay usable for recovery).
void set_count(int n);
int count();

uint64_t content_hash(const uint8_t* p, size_t n);

// Makes `bytes` the newest version of `file` (a file name of the card folder) in `store`, unless its content is
// already the newest version. An older version with the same content is removed (the new one replaces it), then
// the oldest versions beyond count() are removed. The version file is written crash-safely (storage.h, in order
// with the card's own replacements). Returns true if a version file was written. `forced` (a restore by the
// player's choice keeps the file it replaces): the version is kept also when count() is 0, and no version is rotated
// out (the next ordinary keep rotates back to count()).
bool keep(const std::filesystem::path& store, const std::string& file, const uint8_t* bytes, size_t size,
          size_t content_offset, bool forced = false);

// The versions of `file` in `store`, newest first (from the in-memory index; the folder is listed once).
std::vector<Version> versions(const std::filesystem::path& store, const std::string& file);

// Removes leftover temporary files of interrupted version writes (their content is still in the card folder).
// Call only while no replacement is pending (storage::wait_pending).
void clean_store(const std::filesystem::path& store);

// Forgets the in-memory index (card::shutdown, tests).
void forget();

}  // namespace fzgx::port::card::backup
