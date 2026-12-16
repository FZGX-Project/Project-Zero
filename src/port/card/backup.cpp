// Rotating backups of the files of the card folders (see backup.h).
#include "backup.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <system_error>

#include "port.h"
#include "storage.h"

namespace fs = std::filesystem;

namespace fzgx::port::card::backup {

namespace {

int g_count = kDefaultCount;
// Versions of each file, oldest first, by "<store>/<file>" (file name lower-cased: host names are unique without
// regard to case). Loaded from the folder at the first use, then kept up to date here, so that no folder listing
// or read has to wait for replacements still in flight (storage.h deferred durability).
std::map<std::string, std::vector<Version>> g_index;

bool parse_name(const std::string& name, uint64_t& seq, uint64_t& hash) {
  const size_t dash = name.find('-');
  const size_t dot = name.find('.', dash == std::string::npos ? 0 : dash);
  if (dash == std::string::npos || dash == 0 || dot == std::string::npos || dot - dash - 1 != 16) return false;
  seq = 0;
  for (size_t i = 0; i < dash; i++) {
    if (name[i] < '0' || name[i] > '9') return false;
    seq = seq * 10 + static_cast<uint64_t>(name[i] - '0');
  }
  hash = 0;
  for (size_t i = dash + 1; i < dot; i++) {
    const char ch = name[i];
    int v;
    if (ch >= '0' && ch <= '9')
      v = ch - '0';
    else if (ch >= 'a' && ch <= 'f')
      v = ch - 'a' + 10;
    else
      return false;
    hash = (hash << 4) | static_cast<uint64_t>(v);
  }
  return name.find('.', dot + 1) == std::string::npos;  // "<seq>-<hash>.<ext>", not a temporary file
}

std::vector<Version>& index(const fs::path& store, const std::string& file) {
  const std::string key = storage::to_utf8(store) + "/" + storage::lower(file);
  auto it = g_index.find(key);
  if (it != g_index.end()) return it->second;
  std::vector<Version>& list = g_index[key];
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(store / storage::from_utf8(file), ec)) {
    std::error_code e2;
    if (!de.is_regular_file(e2)) continue;
    Version v;
    if (!parse_name(storage::to_utf8(de.path().filename()), v.seq, v.hash)) continue;
    v.path = de.path();
    list.push_back(v);
  }
  std::sort(list.begin(), list.end(), [](const Version& a, const Version& b) { return a.seq < b.seq; });
  return list;
}

}  // namespace

void set_count(int n) { g_count = std::clamp(n, 0, kMaxCount); }
int count() { return g_count; }

uint64_t content_hash(const uint8_t* p, size_t n) {
  uint64_t h = 0xCBF29CE484222325ull;  // FNV-1a 64
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 0x100000001B3ull;
  }
  return h;
}

bool keep(const fs::path& store, const std::string& file, const uint8_t* bytes, size_t size, size_t content_offset,
          bool forced) {
  if ((g_count <= 0 && !forced) || content_offset > size) return false;
  std::vector<Version>& list = index(store, file);
  const uint64_t hash = content_hash(bytes + content_offset, size - content_offset);
  if (!list.empty() && list.back().hash == hash) return false;  // already the newest version
  for (auto it = list.begin(); it != list.end();) {  // an older version with this content: replaced by the new one
    if (it->hash == hash) {
      storage::remove_ordered(it->path);
      it = list.erase(it);
    } else {
      ++it;
    }
  }
  Version v;
  v.seq = list.empty() ? 1 : list.back().seq + 1;
  v.hash = hash;
  char name[64];
  std::snprintf(name, sizeof name, "%06llu-%016llx", static_cast<unsigned long long>(v.seq),
                static_cast<unsigned long long>(hash));
  const fs::path dir = store / storage::from_utf8(file);
  v.path = dir / (std::string(name) + storage::to_utf8(storage::from_utf8(file).extension()));
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (!storage::write_atomic(v.path, bytes, size)) {
    log("card: could not write the backup %s\n", storage::to_utf8(v.path).c_str());
    return false;
  }
  list.push_back(v);
  while (!forced && list.size() > static_cast<size_t>(g_count)) {
    storage::remove_ordered(list.front().path);
    list.erase(list.begin());
  }
  return true;
}

std::vector<Version> versions(const fs::path& store, const std::string& file) {
  std::vector<Version> list = index(store, file);
  std::reverse(list.begin(), list.end());
  return list;
}

void clean_store(const fs::path& store) {
  std::error_code ec;
  for (const fs::directory_entry& folder : fs::directory_iterator(store, ec)) {
    std::error_code e2;
    if (!folder.is_directory(e2)) continue;
    for (const fs::directory_entry& de : fs::directory_iterator(folder.path(), e2)) {
      std::error_code e3;
      const std::string name = storage::to_utf8(de.path().filename());
      if (de.is_regular_file(e3) && name.size() > 4 && storage::lower(name.substr(name.size() - 4)) == ".tmp")
        fs::remove(de.path(), e3);
    }
  }
}

void forget() { g_index.clear(); }

}  // namespace fzgx::port::card::backup
