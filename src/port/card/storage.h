// Host file helpers shared by the pad and card modules: crash-safe file replacement and a tiny INI
// reader. Paths given as std::string are UTF-8 (options().save_dir).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fzgx::port::storage {

// Suffix of the temporary file write_atomic() writes next to its target. A file with this suffix
// can only be left behind by a process that died mid-write; its target is then still intact.
constexpr const char* kTempSuffix = ".tmp";

// Replaces `path` with `size` bytes crash-safely: writes `path` + kTempSuffix, flushes it to the
// disk, then renames it over `path` (an atomic replacement on NTFS and POSIX file systems). On
// failure `path` is untouched, the temporary file is removed and false is returned.
bool write_atomic(const std::filesystem::path& path, const void* data, size_t size);
bool write_atomic(const std::filesystem::path& path, const std::string& text);

// Deferred durability (real-time play): write_atomic() still writes the whole temporary file at once
// (so a full disk or a missing folder is reported to the caller), but flushing it to the disk and the
// rename over the target -- tens of milliseconds, which froze the picture while the game saved -- run
// on a background thread, in order. The temporary files get unique names (`path`.<n> + kTempSuffix);
// a crash before the rename leaves the old version, as before. Reading a file (read_all, read_ini)
// waits for the pending replacements; so must every other direct access to the files' folder
// (wait_pending), and the program's exit does. Off by default (tests, virtual time).
void set_deferred_durability(bool on);
void wait_pending();

// Removes `path` in order with the pending replacements: with deferred durability the removal is queued behind
// them (a replacement of `path` queued earlier cannot bring it back, a removal never waits); otherwise at once.
// Returns false if an immediate removal failed (a queued one only logs a failure). A missing file is no failure.
bool remove_ordered(const std::filesystem::path& path);

bool read_all(const std::filesystem::path& path, std::vector<uint8_t>& out);

// The session lock (card::begin_session): an operating-system lock on the existing file `path`, held by this process
// until release_session_lock() or its end (the system releases it also when the process dies, so a crash leaves the
// file but not the lock). Windows: an open handle that denies writing; POSIX: flock. One lock per process.
bool hold_session_lock(const std::filesystem::path& path);
void release_session_lock();
bool holding_session_lock();  // this process holds it
// Whether another process holds the session lock on `path` (false if the file does not exist).
bool session_lock_held_elsewhere(const std::filesystem::path& path);

std::filesystem::path from_utf8(const std::string& s);
std::string to_utf8(const std::filesystem::path& p);

// "[section]" and "key = value" lines. Lines whose first non-blank character is ';' or '#' are
// comments (values themselves may contain any character, e.g. the key name ";"). Section and key
// names are lower-cased; values are trimmed.
struct IniEntry {
  std::string section, key, value;
};
std::vector<IniEntry> parse_ini(const std::string& text);
bool read_ini(const std::filesystem::path& path, std::vector<IniEntry>& out);  // false if unreadable

std::string lower(std::string s);
std::string trim(const std::string& s);

}  // namespace fzgx::port::storage
