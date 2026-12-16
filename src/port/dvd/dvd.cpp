// DVD API over the data folder written by the extractor. Paths and entry numbers follow the
// original disc's file system table (sys/fst.bin), so values the game stores stay valid.
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "dolphin/dvd.h"
#include "port.h"
#include "stall_marker.h"

namespace fzgx::port::dvd {

namespace {

struct Entry {
  std::string path;  // "stage/st01.lz" (files only) or "stage" (directories)
  bool is_dir = false;
  u32 disc_offset = 0;
  u32 length = 0;     // files: size; directories: index one past the last child
  u32 parent = 0;
};

std::vector<Entry> g_fst;
std::unordered_map<std::string, s32> g_by_path;  // lower-case path -> entry number
s32 g_current_dir = 0;
DVDDiskID g_disk_id{};
bool g_loaded = false;
std::mutex g_file_mutex;

u32 be32(const uint8_t* p) { return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3]; }

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::vector<uint8_t> read_whole(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void load() {
  if (g_loaded) return;
  g_loaded = true;
  const std::string root = options().data_dir;
  const std::vector<uint8_t> fst = read_whole(root + "/sys/fst.bin");
  const std::vector<uint8_t> boot = read_whole(root + "/sys/boot.bin");
  if (boot.size() >= sizeof g_disk_id) std::memcpy(&g_disk_id, boot.data(), sizeof g_disk_id);
  if (fst.size() < 12) {
    log("dvd: no file system table in %s/sys/fst.bin\n", root.c_str());
    return;
  }
  const u32 count = be32(&fst[8]);
  const size_t names = size_t(count) * 12;
  g_fst.assign(count, Entry{});
  g_fst[0].is_dir = true;
  g_fst[0].length = count;
  // Walk depth-first, keeping a stack of open directories to build full paths.
  std::vector<u32> dirs{0};
  for (u32 i = 1; i < count && names < fst.size(); i++) {
    while (dirs.size() > 1 && i >= g_fst[dirs.back()].length) dirs.pop_back();
    const uint8_t* e = &fst[i * 12];
    std::string name;
    for (size_t p = names + (be32(e) & 0xFFFFFF); p < fst.size() && fst[p]; p++) name += static_cast<char>(fst[p]);
    Entry& out = g_fst[i];
    out.is_dir = e[0] != 0;
    out.parent = dirs.back();
    out.path = dirs.back() == 0 ? name : g_fst[dirs.back()].path + "/" + name;
    if (out.is_dir) {
      out.length = be32(e + 8);
      dirs.push_back(i);
    } else {
      out.disc_offset = be32(e + 4);
      out.length = be32(e + 8);
    }
    g_by_path[lower(out.path)] = static_cast<s32>(i);
  }
}

std::string host_path(s32 entry) { return options().data_dir + "/files/" + g_fst[entry].path; }

}  // namespace

// Resolves a game path (absolute "/stage/x.lz" or relative to the current directory).
s32 lookup(const char* path) {
  load();
  if (!path) return -1;
  std::string p = path;
  std::vector<std::string> parts;
  if (p.empty() || p[0] != '/') {
    if (g_current_dir > 0) {
      std::string base = g_fst[g_current_dir].path;
      size_t start = 0;
      while (start <= base.size()) {
        const size_t slash = base.find('/', start);
        parts.push_back(base.substr(start, slash == std::string::npos ? std::string::npos : slash - start));
        if (slash == std::string::npos) break;
        start = slash + 1;
      }
    }
  }
  size_t start = 0;
  while (start < p.size()) {
    size_t slash = p.find('/', start);
    const std::string comp = p.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    if (comp == "..") {
      if (!parts.empty()) parts.pop_back();
    } else if (!comp.empty() && comp != ".") {
      parts.push_back(comp);
    }
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  std::string joined;
  for (const std::string& s : parts) joined += (joined.empty() ? "" : "/") + s;
  if (joined.empty()) return 0;
  const auto it = g_by_path.find(lower(joined));
  return it == g_by_path.end() ? -1 : it->second;
}

bool read_entry(s32 entry, void* dst, u32 length, u32 offset) {
  const fzgx::stall::Block blocked("disc file read (open, seek, read)");  // the stall catcher's (docs/DIAGNOSTICS.md)
  std::lock_guard<std::mutex> lock(g_file_mutex);
  std::ifstream f(host_path(entry), std::ios::binary);
  if (!f) return false;
  f.seekg(offset);
  f.read(static_cast<char*>(dst), length);
  const auto got = static_cast<u32>(f.gcount());
  if (got < length) std::memset(static_cast<char*>(dst) + got, 0, length - got);
  return true;
}

}  // namespace fzgx::port::dvd

using namespace fzgx::port;

namespace {

// Port-private part of a command block: the entry number of the open file.
s32& entry_of(DVDFileInfo* fi) { return *reinterpret_cast<s32*>(&fi->cb.host); }

}  // namespace

extern "C" {

void DVDInit(void) { dvd::load(); }

BOOL DVDFastOpen(s32 entrynum, DVDFileInfo* fileInfo) {
  dvd::load();
  if (entrynum <= 0 || entrynum >= static_cast<s32>(dvd::g_fst.size()) || dvd::g_fst[entrynum].is_dir) return FALSE;
  std::memset(fileInfo, 0, sizeof *fileInfo);
  fileInfo->startAddr = dvd::g_fst[entrynum].disc_offset;
  fileInfo->length = dvd::g_fst[entrynum].length;
  fileInfo->cb.state = DVD_STATE_END;
  entry_of(fileInfo) = entrynum;
  return TRUE;
}

BOOL DVDOpen(const char* fileName, DVDFileInfo* fileInfo) {
  const s32 e = dvd::lookup(fileName);
  if (e < 0) {
    OSReport("Warning: DVDOpen(): file '%s' was not found\n", fileName);
    return FALSE;
  }
  return DVDFastOpen(e, fileInfo);
}

// The file stays readable: on the console DVDClose only ends the handle, and reads go by the disc
// address kept in it (som.c decodes an .lz archive from a LoadFile that archive.c already closed).
BOOL DVDClose(DVDFileInfo* fileInfo) {
  (void)fileInfo;
  safe_point();
  return TRUE;
}

s32 DVDConvertPathToEntrynum(const char* pathPtr) { return dvd::lookup(pathPtr); }

BOOL DVDChangeDir(const char* dirName) {
  const s32 e = dvd::lookup(dirName);
  if (e < 0 || !dvd::g_fst[e].is_dir) return FALSE;
  dvd::g_current_dir = e;
  return TRUE;
}

s32 DVDReadPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, s32) {
  safe_point();
  if (length < 0 || offset < 0 || static_cast<u32>(offset) > fileInfo->length) return DVD_RESULT_FATAL_ERROR;
  if (!dvd::read_entry(entry_of(fileInfo), addr, static_cast<u32>(length), static_cast<u32>(offset)))
    return DVD_RESULT_FATAL_ERROR;
  fileInfo->cb.transferredSize = static_cast<u32>(length);
  return length;
}

BOOL DVDReadAsyncPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, DVDCallback callback, s32) {
  if (length < 0 || offset < 0 || static_cast<u32>(offset) > fileInfo->length) return FALSE;
  fileInfo->callback = callback;
  fileInfo->cb.addr = addr;
  fileInfo->cb.length = static_cast<u32>(length);
  fileInfo->cb.offset = static_cast<u32>(offset);
  fileInfo->cb.state = DVD_STATE_BUSY;
  // Host reads are fast: do it now, report completion at the next safe point (like the interrupt).
  const bool ok = dvd::read_entry(entry_of(fileInfo), addr, static_cast<u32>(length), static_cast<u32>(offset));
  post_event([fileInfo, length, ok] {
    if (fileInfo->cb.state != DVD_STATE_BUSY) return;  // canceled meanwhile
    fileInfo->cb.transferredSize = ok ? static_cast<u32>(length) : 0;
    fileInfo->cb.state = ok ? DVD_STATE_END : DVD_STATE_FATAL_ERROR;
    if (fileInfo->callback) fileInfo->callback(ok ? length : DVD_RESULT_FATAL_ERROR, fileInfo);
  });
  return TRUE;
}

BOOL DVDCancelAsync(DVDCommandBlock* block, DVDCBCallback callback) {
  if (block->state == DVD_STATE_BUSY) block->state = DVD_STATE_CANCELED;
  if (callback) post_event([block, callback] { callback(0, block); });
  return TRUE;
}

s32 DVDGetCommandBlockStatus(const DVDCommandBlock* block) {
  safe_point();
  return block->state == DVD_STATE_CANCELED ? DVD_STATE_END : block->state;
}

s32 DVDGetDriveStatus(void) {
  safe_point();
  return DVD_STATE_END;
}

DVDDiskID* DVDGetCurrentDiskID(void) {
  dvd::load();
  return &dvd::g_disk_id;
}

}  // extern "C"
