// The long texts' windows of three menu modules (text_windows.h).
#include "text_windows.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>

#include "rel.h"
#include "sha1.h"

namespace fzgx {

namespace fs = std::filesystem;

const TextWindow kTextWindows[kTextWindowCount] = {
    {"the pilots' biographies", "files/fze.profile.rel", 5, 0x0u, 0x82B00u,
     "7b97b5d939d68b4c2b9ed3119481a0ac17bd637d"},
    {"the story chapters' texts", "files/fze.story.rel", 5, 0x12E7Cu, 0xB98u,
     "f44f4cb8392a31a67e353dadbc111fc52075a702"},
    {"the interview's lines", "files/fze.interview.rel", 5, 0x5EE90u, 0x2FC4u,
     "71738d2b8b6823d9af755871cbb48a51bb3a54a0"},
};

bool text_window_from(const std::vector<uint8_t>& rel, const TextWindow& w, std::vector<uint8_t>& out,
                      std::string& why) {
  const uint8_t* bytes = nullptr;
  if (!rel_window(rel.data(), rel.size(), w.section, w.offset, w.size, &bytes)) {
    why = std::string(w.path) + " has no section that holds " + w.name;
    return false;
  }
  if (sha1_hex(bytes, w.size) != w.sha1) {
    why = std::string("the bytes of ") + w.name + " in " + w.path + " differ";
    return false;
  }
  out.assign(bytes, bytes + w.size);
  return true;
}

bool read_text_window(const std::string& dir, const TextWindow& w, std::vector<uint8_t>& out, std::string& why) {
  std::ifstream f(fs::path(dir) / w.path, std::ios::binary);
  if (!f) {
    why = std::string("no ") + w.path;
    return false;
  }
  const std::vector<uint8_t> rel((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return text_window_from(rel, w, out, why);
}

namespace {

// One file's answer and what it was given for.
struct Checked {
  uintmax_t size = 0;
  fs::file_time_type time{};
  bool ok = false;
};
std::mutex g_checked_lock;
std::map<std::string, Checked> g_checked;  // by the file's path

bool window_file_valid(const std::string& dir, const TextWindow& w) {
  const fs::path path = fs::path(dir) / w.path;
  std::error_code ec;
  const uintmax_t size = fs::file_size(path, ec);
  if (ec) return false;
  const fs::file_time_type time = fs::last_write_time(path, ec);
  if (ec) return false;
  const std::string key = path.generic_string();
  {
    std::lock_guard<std::mutex> lock(g_checked_lock);
    const auto it = g_checked.find(key);
    if (it != g_checked.end() && it->second.size == size && it->second.time == time) return it->second.ok;
  }
  std::vector<uint8_t> bytes;
  std::string why;
  const bool ok = read_text_window(dir, w, bytes, why);
  std::lock_guard<std::mutex> lock(g_checked_lock);
  g_checked[key] = Checked{size, time, ok};
  return ok;
}

}  // namespace

bool text_windows_valid(const std::string& dir) {
  for (const TextWindow& w : kTextWindows)
    if (!window_file_valid(dir, w)) return false;
  return true;
}

}  // namespace fzgx
