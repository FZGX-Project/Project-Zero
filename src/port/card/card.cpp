// CARD API on folders of .gci files (docs/INPUT_AND_SAVES.md).
//
// Each slot holds a card folder (<save_dir>/card_a, <save_dir>/card_b by default, configured in
// <save_dir>/memcard.ini). A card folder contains one standard .gci file per save and card.ini (the
// card's serial number, font encoding, size and the directory order). Mounting loads the whole card
// into memory; every change is written through at once with a crash-safe replacement of the
// affected file, so a crash or power loss leaves either the old or the new version of a save. In
// real-time play the flush to the disk and the final rename run in the background (storage.h
// "deferred durability"); operations that touch the folder directly wait for them first.
//
// Semantics follow the console library: result codes, the control-block BUSY rule (one operation
// per slot at a time; CARDGetResultCode returns the last result), access rules (own game + company,
// or PUBLIC for reading), directory slots 0..126, free blocks, CARDGetXferredBytes progress.
// Asynchronous operations do their host I/O at once and complete at the next safe point, where the
// callback runs (like the EXI interrupt); synchronous variants complete before returning.
//
// Beyond the console (this is a port of one game, not of the console): the previous versions of every save and of
// card.ini are kept in rotating backups (backup.h), every mount checks every save (the GCI structure and the game's
// own check, set_save_check) and replaces a damaged one by its newest intact backup, and the start after a crash
// does the same for all card folders (begin_session). See docs/INPUT_AND_SAVES.md "Backups and recovery".
#include "dolphin/card.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "backup.h"
#include "card_internal.h"
#include "dolphin/dvd.h"
#include "dolphin/os.h"
#include "port.h"
#include "storage.h"

namespace fs = std::filesystem;

namespace fzgx::port::card {

namespace {

constexpr const char* kCardInfoFile = "card.ini";
constexpr const char* kSlotsFile = "memcard.ini";
constexpr const char* kSessionMark = "session.lock";
constexpr const char* kBackupFolder = "backups";
constexpr const char* kRecoveryLog = "recovery.log";
constexpr int kDefaultSizeMbit = CARD_SIZE_MBIT_16;
constexpr s32 kSector = CARD_SECTOR_SIZE;

struct File {
  bool used = false;
  DirEntry ent;
  std::string host;           // file name in the card folder (UTF-8)
  std::vector<uint8_t> data;  // ent.length * kSector bytes
};

struct Card {
  // slot
  bool inserted = false;
  fs::path dir;
  int probe_mbit = 0;  // size reported by CARDProbeEx (0 = not looked up yet)
  // control block
  bool attached = false;  // mounted (or mount failed with BROKEN/ENCODING: check/format possible)
  s32 result = CARD_RESULT_NOCARD;
  s32 xferred = 0;
  uint32_t generation = 0;  // bumped when the card goes away; stale completions are dropped
  CARDCallback detach_callback = nullptr;
  DVDDiskID disk_id{};
  // mounted contents
  s32 state = CARD_RESULT_NOCARD;  // READY, BROKEN or ENCODING while attached
  int size_mbit = kDefaultSizeMbit;
  u64 serial = 0;
  u16 encoding = CARD_ENCODE_ANSI;
  bool info_valid = false;
  std::string info_text;  // card.ini as last read or written: its previous version when it is replaced
  std::vector<File> files = std::vector<File>(CARD_MAX_FILE);
  std::vector<std::string> bad;  // .gci files that are damaged or do not fit (CARDCheck moves them aside)
};

bool g_initialized = false;
Card g_card[CARD_NUM_CHANS];
u16 g_encode = CARD_ENCODE_ANSI;  // the US console's font encoding
int g_new_card_mbit = kDefaultSizeMbit;
SaveCheckFn g_check = nullptr;
std::vector<std::string> g_recovery;
// Damaged-save notices (take_recovery_events): the events not taken yet, the unrepairable files already reported in
// this run ("<path>|<content hash>"), the app's hook and the card whose mount runs it now.
std::mutex g_events_mutex;
std::vector<RecoveryEvent> g_events;
std::set<std::string> g_reported;
void (*g_recovery_hook)() = nullptr;
const Card* g_hook_card = nullptr;
bool g_at_start = false;  // begin_session's check after a crash is running
DescribeFn g_describe = nullptr;

// ---- small helpers ------------------------------------------------------------------------------

u16 get16(const uint8_t* p) { return static_cast<u16>((p[0] << 8) | p[1]); }
u32 get32(const uint8_t* p) { return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3]; }
void put16(uint8_t* p, u16 v) {
  p[0] = static_cast<uint8_t>(v >> 8);
  p[1] = static_cast<uint8_t>(v);
}
void put32(uint8_t* p, u32 v) {
  put16(p, static_cast<u16>(v >> 16));
  put16(p + 2, static_cast<u16>(v));
}

bool valid_size(int mbit) { return mbit == 4 || mbit == 8 || mbit == 16 || mbit == 32 || mbit == 64 || mbit == 128; }

// File time stamps: seconds since 2000-01-01 00:00 local time, the console clock (port.h console_time(); a fixed
// start date in virtual time, so that results are reproducible).
u32 card_time() { return static_cast<u32>(OSTicksToSeconds(console_time())); }

// A new card's serial number (formatting makes a new one) for the card in slot `slot` (0, 1; -1 = a card folder in no
// slot). In virtual time a fixed sequence per run (saves can contain the serial number).
u64 new_serial(int slot) {
  static u32 made = 0;
  if (virtual_time()) return 0x0F2E0A0000000000ull | (static_cast<u64>(slot < 0 ? 0 : slot) << 16) | ++made;
  std::random_device rd;
  u64 v = (u64(rd()) << 32) ^ rd() ^ static_cast<u64>(std::chrono::steady_clock::now().time_since_epoch().count());
  return v ? v : 1;
}

// The console's file name comparison: equal up to CARD_FILENAME_MAX characters, and a longer
// `name` does not match a 32-character entry.
bool same_name(const DirEntry& e, const char* name) {
  for (int i = 0; i < CARD_FILENAME_MAX; i++) {
    if (e.fileName[i] != name[i]) return false;
    if (name[i] == '\0') return true;
  }
  return name[CARD_FILENAME_MAX] == '\0';
}

bool same_file(const DirEntry& a, const DirEntry& b) {
  return std::memcmp(a.gameName, b.gameName, 4) == 0 && std::memcmp(a.company, b.company, 2) == 0 &&
         std::memcmp(a.fileName, b.fileName, CARD_FILENAME_MAX) == 0;
}

// Own files (game + company of the disk ID) are fully accessible; others are NOPERM.
s32 access(const Card& c, const File& f) {
  if (!f.used) return CARD_RESULT_NOFILE;
  if (std::memcmp(f.ent.gameName, c.disk_id.gameName, 4) == 0 && std::memcmp(f.ent.company, c.disk_id.company, 2) == 0)
    return CARD_RESULT_READY;
  return CARD_RESULT_NOPERM;
}

// Reading is also allowed for other games' PUBLIC files.
s32 readable(const Card& c, const File& f) {
  const s32 r = access(c, f);
  if (r == CARD_RESULT_NOPERM && (f.ent.permission & CARD_ATTR_PUBLIC)) return CARD_RESULT_READY;
  return r;
}

int used_blocks(const Card& c) {
  int n = 0;
  for (const File& f : c.files)
    if (f.used) n += f.ent.length;
  return n;
}

int find_file(const Card& c, const char* name) {
  for (int i = 0; i < CARD_MAX_FILE; i++)
    if (access(c, c.files[i]) == CARD_RESULT_READY && same_name(c.files[i].ent, name)) return i;
  return -1;
}

// ---- host files ---------------------------------------------------------------------------------

fs::path host_path(const Card& c, const std::string& host) { return c.dir / storage::from_utf8(host); }

bool info_text_valid(const std::string& text);
fs::path backup_store(const Card& c);

bool write_info(Card& c) {
  char serial[32];
  std::snprintf(serial, sizeof serial, "%016llX", static_cast<unsigned long long>(c.serial));
  std::string t;
  // (the program's name before 0.1.9 stays in this first line: card.ini is part of the memory card, whose files stay
  // byte for byte as they were - tools/render/vk_guard.py compares them)
  t += "; F-Zero GX native: memory card. The saves are the .gci files in this folder (standard GCI\n";
  t += "; format: 64-byte directory entry + data). Do not edit while the game is running.\n";
  t += "serial = " + std::string(serial) + "\n";
  t += "encoding = " + std::string(c.encoding == CARD_ENCODE_SJIS ? "sjis" : "ansi") + "\n";
  t += "size_mbit = " + std::to_string(c.size_mbit) + "\n";
  t += "\n[directory]\n";
  for (int i = 0; i < CARD_MAX_FILE; i++)
    if (c.files[i].used) t += std::to_string(i) + " = " + c.files[i].host + "\n";
  std::error_code ec;
  fs::create_directories(c.dir, ec);
  // The version it replaces becomes a backup (if intact: the serial number in it ties the game data to the card).
  if (!c.info_text.empty() && c.info_text != t && info_text_valid(c.info_text))
    backup::keep(backup_store(c), kCardInfoFile, reinterpret_cast<const uint8_t*>(c.info_text.data()),
                 c.info_text.size(), 0);
  if (!storage::write_atomic(c.dir / kCardInfoFile, t)) return false;
  c.info_text = t;
  return true;
}

bool persist(const Card& c, const File& f) {
  std::vector<uint8_t> bytes(kGciHeaderSize + f.data.size());
  encode_header(f.ent, bytes.data());
  if (!f.data.empty()) std::memcpy(bytes.data() + kGciHeaderSize, f.data.data(), f.data.size());
  std::error_code ec;
  fs::create_directories(c.dir, ec);
  if (!storage::write_atomic(host_path(c, f.host), bytes.data(), bytes.size())) {
    log("card: could not write %s\n", storage::to_utf8(host_path(c, f.host)).c_str());
    return false;
  }
  return true;
}

// A host file name for `e` not used by another file of the card (`exclude` = the file itself).
std::string unique_host(const Card& c, const DirEntry& e, int exclude) {
  const std::string base = host_file_name(e);
  const std::string stem = base.substr(0, base.size() - 4);
  for (int n = 1;; n++) {
    const std::string cand = n == 1 ? base : stem + "~" + std::to_string(n) + ".gci";
    const std::string lc = storage::lower(cand);
    if (exclude >= 0 && storage::lower(c.files[exclude].host) == lc) return cand;
    bool taken = false;
    for (int i = 0; i < CARD_MAX_FILE && !taken; i++) taken = c.files[i].used && storage::lower(c.files[i].host) == lc;
    for (const std::string& b : c.bad) taken = taken || storage::lower(b) == lc;
    std::error_code ec;
    if (!taken && fs::exists(host_path(c, cand), ec)) taken = true;
    if (!taken) return cand;
  }
}

// First block of a new file: the first run of free blocks (by the start/length of the existing
// files) that fits, else the first free block. Informational only (GCI startBlock, iBlock).
u16 alloc_start(const Card& c, int blocks) {
  const int total = c.size_mbit * 16;
  std::vector<bool> busy(static_cast<size_t>(total), false);
  for (int b = 0; b < CARD_NUM_SYSTEM_BLOCK && b < total; b++) busy[b] = true;
  for (const File& f : c.files)
    if (f.used)
      for (int b = f.ent.startBlock; b < f.ent.startBlock + f.ent.length && b < total; b++) busy[b] = true;
  for (int s = CARD_NUM_SYSTEM_BLOCK; s + blocks <= total; s++) {
    bool fits = true;
    for (int k = 0; k < blocks && fits; k++) fits = !busy[s + k];
    if (fits) return static_cast<u16>(s);
  }
  for (int s = CARD_NUM_SYSTEM_BLOCK; s < total; s++)
    if (!busy[s]) return static_cast<u16>(s);
  return CARD_NUM_SYSTEM_BLOCK;
}

bool has_suffix(const std::string& s, const char* suffix) {
  const size_t n = std::strlen(suffix);
  return s.size() >= n && storage::lower(s.substr(s.size() - n)) == suffix;
}

void clear_contents(Card& c) {
  for (File& f : c.files) f = File{};
  c.bad.clear();
}

// ---- card.ini --------------------------------------------------------------------------------------------

struct InfoFields {
  u64 serial = 0;
  u16 encoding = CARD_ENCODE_ANSI;
  int size_mbit = kDefaultSizeMbit;
  bool have_serial = false, have_encoding = false, have_size = false;
  bool valid() const { return have_serial && have_encoding && have_size; }
};

InfoFields parse_info(const std::string& text, std::vector<std::pair<int, std::string>>* listed) {
  InfoFields f;
  for (const storage::IniEntry& e : storage::parse_ini(text)) {
    if (e.section.empty()) {
      if (e.key == "serial") {
        char* end = nullptr;
        const unsigned long long v = std::strtoull(e.value.c_str(), &end, 16);
        if (end && !*end && !e.value.empty() && v) {
          f.serial = v;
          f.have_serial = true;
        }
      } else if (e.key == "encoding") {
        const std::string v = storage::lower(e.value);
        if (v == "ansi" || v == "sjis") {
          f.encoding = v == "sjis" ? CARD_ENCODE_SJIS : CARD_ENCODE_ANSI;
          f.have_encoding = true;
        }
      } else if (e.key == "size_mbit") {
        const int v = std::atoi(e.value.c_str());
        if (valid_size(v)) {
          f.size_mbit = v;
          f.have_size = true;
        }
      }
    } else if (e.section == "directory" && listed) {
      char* end = nullptr;
      const long slot = std::strtol(e.key.c_str(), &end, 10);
      if (end && !*end && slot >= 0 && slot < CARD_MAX_FILE) listed->emplace_back(static_cast<int>(slot), e.value);
    }
  }
  return f;
}

bool info_text_valid(const std::string& text) { return parse_info(text, nullptr).valid(); }

// Reads card.ini. Returns false if it does not exist (a new card); sets info_valid.
bool read_info(Card& c, std::vector<std::pair<int, std::string>>& listed) {
  c.info_valid = false;
  c.size_mbit = g_new_card_mbit;
  c.encoding = g_encode;
  c.serial = 0;
  c.info_text.clear();
  const fs::path p = c.dir / kCardInfoFile;
  std::error_code ec;
  if (!fs::exists(p, ec)) return false;
  std::vector<uint8_t> bytes;
  if (!storage::read_all(p, bytes)) return true;
  c.info_text.assign(bytes.begin(), bytes.end());
  const InfoFields f = parse_info(c.info_text, &listed);
  if (f.have_serial) c.serial = f.serial;
  if (f.have_encoding) c.encoding = f.encoding;
  if (f.have_size) c.size_mbit = f.size_mbit;
  c.info_valid = f.valid();
  return true;
}

// ---- damage checks, backups, recovery ----------------------------------------------------------------------

// The GCI structure: a directory entry consistent with the file's size and a valid file name.
bool gci_consistent(const std::vector<uint8_t>& bytes, DirEntry& e) {
  if (bytes.size() < kGciHeaderSize) return false;
  e = decode_header(bytes.data());
  return e.length > 0 && bytes.size() == kGciHeaderSize + size_t(e.length) * kSector && e.gameName[0] != 0xFF &&
         e.fileName[0] != '\0' && static_cast<u8>(e.fileName[0]) != 0xFF;
}

// A whole .gci file: damaged if its structure is broken or the game's check fails (`why` says which).
SaveCheck check_gci(const std::vector<uint8_t>& bytes, const char** why) {
  DirEntry e;
  if (!gci_consistent(bytes, e)) {
    if (why) *why = "truncated, or its directory entry is inconsistent";
    return SaveCheck::kDamaged;
  }
  if (!g_check) return SaveCheck::kUnknown;
  const SaveCheck r = g_check(e, bytes.data() + kGciHeaderSize, bytes.size() - kGciHeaderSize);
  if (r == SaveCheck::kDamaged && why) *why = "the game's checksum does not match";
  if (r == SaveCheck::kConsoleFile && why)
    *why =
        "it is a save of a GameCube or Dolphin, which the game cannot read as it is: import it with \"Import .gci "
        "files...\" on the launcher's Saves page";
  return r;
}

// What the card layer cannot use as a save: a damaged file, and a save of a GameCube or Dolphin (the game cannot read
// it as it is). Neither is kept as a backup, restored, or offered as a backup.
bool damaged(SaveCheck r) { return r == SaveCheck::kDamaged || r == SaveCheck::kConsoleFile; }

// Equal from `offset` on (for .gci files: the data, without the directory entry and its time stamp).
bool same_data(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, size_t offset) {
  return a.size() == b.size() &&
         (a.size() <= offset || std::memcmp(a.data() + offset, b.data() + offset, a.size() - offset) == 0);
}

std::vector<uint8_t> file_image(const File& f) {
  std::vector<uint8_t> bytes(kGciHeaderSize + f.data.size());
  encode_header(f.ent, bytes.data());
  if (!f.data.empty()) std::memcpy(bytes.data() + kGciHeaderSize, f.data.data(), f.data.size());
  return bytes;
}

// <save_dir>/backups (without a save folder: "backups" next to the card folder).
fs::path backups_root(const Card& c) {
  const std::string& save = options().save_dir;
  if (save.empty()) return c.dir.parent_path() / kBackupFolder;
  return storage::from_utf8(save) / kBackupFolder;
}

// The backup store of a card: backups/<card folder name>; a card folder outside the save folder gets a hash of its
// path appended (two such folders can have the same name).
fs::path backup_store(const Card& c) {
  fs::path dir = c.dir.lexically_normal();
  if (dir.filename().empty()) dir = dir.parent_path();  // trailing separator
  const std::string& save = options().save_dir;
  fs::path rel;
  if (!save.empty()) rel = dir.lexically_relative(storage::from_utf8(save).lexically_normal());
  const std::string first = rel.empty() ? std::string() : storage::to_utf8(*rel.begin());
  if (!rel.empty() && std::distance(rel.begin(), rel.end()) == 1 && first != ".." && first != ".")
    return backups_root(c) / rel;
  std::error_code ec;
  const std::string abs = storage::to_utf8(fs::absolute(dir, ec));
  char tag[16];
  std::snprintf(tag, sizeof tag, "-%08x",
                static_cast<unsigned>(backup::content_hash(reinterpret_cast<const uint8_t*>(abs.data()), abs.size())));
  return backups_root(c) / (storage::to_utf8(dir.filename()) + tag);
}

// Keeps a version (a whole .gci file) of the card file `host` when it is worth keeping: a damaged version cannot be
// recovered from and would push intact ones out of the rotation; a file that was created but never written (all
// data zero) is no save yet.
void keep_gci(const Card& c, const std::string& host, const std::vector<uint8_t>& bytes) {
  if (backup::count() <= 0) return;
  const SaveCheck r = check_gci(bytes, nullptr);
  if (damaged(r)) return;
  if (r == SaveCheck::kUnknown &&
      std::all_of(bytes.begin() + kGciHeaderSize, bytes.end(), [](uint8_t b) { return b == 0; }))
    return;
  backup::keep(backup_store(c), host, bytes.data(), bytes.size(), kGciHeaderSize);
}

void keep_info(const Card& c, const std::vector<uint8_t>& bytes) {
  if (backup::count() > 0 && info_text_valid(std::string(bytes.begin(), bytes.end())))
    backup::keep(backup_store(c), kCardInfoFile, bytes.data(), bytes.size(), 0);
}

int slot_of(const Card& c) { return &c >= g_card && &c < g_card + CARD_NUM_CHANS ? static_cast<int>(&c - g_card) : -1; }

RecoveryEvent new_event(const Card& c, RecoveryEvent::Kind kind, const std::string& file, const std::string& why) {
  RecoveryEvent ev;
  ev.kind = kind;
  ev.at_start = g_at_start;
  ev.slot = slot_of(c);
  ev.card_dir = storage::to_utf8(c.dir);
  ev.backup_dir = storage::to_utf8(backup_store(c));
  ev.file = file;
  ev.why = why;
  return ev;
}

void push_event(RecoveryEvent ev) {
  std::lock_guard<std::mutex> lock(g_events_mutex);
  g_events.push_back(std::move(ev));
}

bool have_events() {
  std::lock_guard<std::mutex> lock(g_events_mutex);
  return !g_events.empty();
}

// Records what the recovery did: the log, the list for the app and <save_dir>/backups/recovery.log.
void note_recovery(const Card& c, const std::string& what) {
  const std::string line = storage::to_utf8(c.dir.filename()) + ": " + what;
  log("card: %s\n", line.c_str());
  g_recovery.push_back(line);
  const fs::path root = backups_root(c);
  std::error_code ec;
  fs::create_directories(root, ec);
  std::ofstream out(root / kRecoveryLog, std::ios::app | std::ios::binary);
  if (!out) return;
  const std::time_t now = std::time(nullptr);
  char when[32] = "";
  if (const std::tm* tm = std::localtime(&now)) std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", tm);
  out << when << "  " << line << "\n";
}

// A free name for keeping the damaged file `path` aside: <name>.bad, <name>.bad2, ...
fs::path bad_name(const fs::path& path) {
  fs::path to = path;
  to += ".bad";
  std::error_code ec;
  for (int n = 2; fs::exists(to, ec); n++) {
    to = path;
    to += ".bad" + std::to_string(n);
  }
  return to;
}

// Replaces the damaged file `path` of the card by `bytes` (the backup `from`) and keeps the damaged one as *.bad.
bool restore(const Card& c, const fs::path& path, const std::vector<uint8_t>& bytes, const fs::path& from,
             const char* why, bool console) {
  const fs::path bad = bad_name(path);
  std::error_code ec;
  fs::copy_file(path, bad, ec);  // a copy: until the replacement lands the file stays where it is
  if (ec) {
    ec.clear();
    fs::rename(path, bad, ec);
  }
  if (ec) {
    log("card: cannot move the damaged %s aside; it is not restored\n", storage::to_utf8(path).c_str());
    return false;
  }
  if (!storage::write_atomic(path, bytes.data(), bytes.size())) {
    log("card: could not restore %s\n", storage::to_utf8(path).c_str());
    return false;
  }
  note_recovery(c, storage::to_utf8(path.filename()) + (console ? " could not be used (" : " was damaged (") + why +
                       "): restored its backup " + storage::to_utf8(from.filename()) + ", the " +
                       (console ? "GameCube / Dolphin save" : "damaged file") + " is kept as " +
                       storage::to_utf8(bad.filename()));
  RecoveryEvent ev = new_event(c, RecoveryEvent::Kind::kRestored, storage::to_utf8(path.filename()), why);
  ev.kept_as = storage::to_utf8(bad);
  ev.console_file = console;
  ev.backup = storage::to_utf8(from);
  DirEntry e;
  if (has_suffix(ev.file, ".gci") && gci_consistent(bytes, e)) ev.backup_time = e.time;
  push_event(std::move(ev));
  return true;
}

// A copy of `bytes` among the files kept aside for `path` (<name>.bad, .bad2, ...), or "" if there is none.
fs::path kept_copy(const fs::path& path, const std::vector<uint8_t>& bytes) {
  const std::string prefix = storage::lower(storage::to_utf8(path.filename())) + ".bad";
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(path.parent_path(), ec)) {
    std::error_code e2;
    const std::string name = storage::lower(storage::to_utf8(de.path().filename()));
    if (name.rfind(prefix, 0) != 0 || !de.is_regular_file(e2) || de.file_size(e2) != bytes.size()) continue;
    std::vector<uint8_t> other;
    if (storage::read_all(de.path(), other) && other == bytes) return de.path();
  }
  return {};
}

// A damaged file without an intact backup: reported once per run and content (every mount checks it again). One the
// game's check rejects (its directory entry is intact) stays where it is, for the game to report, and a copy is kept
// aside (the game offers to delete it: the copy is all that would remain of it); a structurally broken file makes
// the mount report the whole card as damaged, and the game's CARDCheck then moves it aside (repair) - to the name
// predicted here; a broken card.ini is rewritten by CARDCheck. A save of a GameCube or Dolphin (`console`) is moved
// aside at once: it is no damage of the player's save, the game would only offer to delete it (it is imported instead).
void report_unrepaired(const Card& c, const fs::path& path, const std::vector<uint8_t>& bytes, bool readable,
                       bool entry_intact, const std::string& why, bool console) {
  char hash[24];
  std::snprintf(hash, sizeof hash, "|%016llx",
                static_cast<unsigned long long>(readable ? backup::content_hash(bytes.data(), bytes.size()) : 0));
  if (!g_reported.insert(storage::lower(storage::to_utf8(path)) + hash).second) return;
  const std::string name = storage::to_utf8(path.filename());
  RecoveryEvent ev = new_event(c, RecoveryEvent::Kind::kNotRepaired, name, why);
  std::string what;
  if (storage::lower(name) == kCardInfoFile) {
    ev.card_broken = true;
    what = "the card will be reported as damaged and get a new card.ini";
  } else if (!entry_intact) {
    ev.card_broken = true;
    const fs::path aside = bad_name(path);
    ev.kept_as = storage::to_utf8(aside);
    what =
        "the card will be reported as damaged; its check moves the file aside as " + storage::to_utf8(aside.filename());
  } else if (console && [&] {
               const fs::path aside = bad_name(path);
               std::error_code ec;
               fs::rename(path, aside, ec);
               if (ec) return false;
               ev.console_file = true;
               ev.kept_as = storage::to_utf8(aside);
               return true;
             }()) {
    note_recovery(c, name + " (" + why + ") was moved aside as " +
                         storage::to_utf8(fs::path(storage::from_utf8(ev.kept_as)).filename()) +
                         ": the game does not see it");
    push_event(std::move(ev));
    return;
  } else {
    fs::path kept = kept_copy(path, bytes);
    if (kept.empty()) {
      kept = bad_name(path);
      if (!storage::write_atomic(kept, bytes.data(), bytes.size())) kept.clear();
    }
    ev.kept_as = storage::to_utf8(kept);
    what = kept.empty() ? std::string("the game will report it as damaged")
                        : "the game will report it as damaged; a copy is kept as " + storage::to_utf8(kept.filename());
  }
  note_recovery(c, name + " is damaged (" + why + ") and has no intact backup: " + what);
  push_event(std::move(ev));
}

bool is_card_file(const std::string& name) { return has_suffix(name, ".gci") || storage::lower(name) == kCardInfoFile; }

// Temporary files of replacements a crash interrupted (storage::write_atomic: "<target>.tmp", with deferred
// durability "<target>.<n>.tmp"). They are complete (the game was told the save is done) unless the crash hit the
// write itself: the newest complete one becomes the file, the version it replaces and the other complete ones
// become backups, incomplete ones are removed (their target is intact).
struct TempFile {
  fs::path path;
  fs::file_time_type time;
  unsigned long long n = 0;
};

void finish_interrupted(const Card& c, const std::string& target, std::vector<TempFile>& temps) {
  std::sort(temps.begin(), temps.end(), [](const TempFile& a, const TempFile& b) {
    return a.time != b.time ? a.time > b.time : a.n > b.n;  // newest first
  });
  const bool info = storage::lower(target) == kCardInfoFile;
  const size_t offset = info ? 0 : kGciHeaderSize;
  auto usable = [info](const std::vector<uint8_t>& b) {
    return info ? info_text_valid(std::string(b.begin(), b.end())) : !damaged(check_gci(b, nullptr));
  };
  std::vector<std::vector<uint8_t>> complete;  // newest first
  for (const TempFile& t : temps) {
    std::vector<uint8_t> b;
    if (storage::read_all(t.path, b) && usable(b)) complete.push_back(std::move(b));
  }
  // The temporary files go first: with deferred durability the replacement below writes a temporary file of its
  // own, which could have the name of one of these (the numbers start again in every run).
  for (const TempFile& t : temps) {
    std::error_code ec;
    fs::remove(t.path, ec);
  }
  if (complete.empty()) return;
  const fs::path path = c.dir / storage::from_utf8(target);
  std::vector<uint8_t> current;
  std::error_code ec;
  const bool have = fs::exists(path, ec) && storage::read_all(path, current);
  if (have && current == complete.front()) return;
  // The versions it replaces, oldest first, each kept only if its data differs from the next one's.
  std::vector<const std::vector<uint8_t>*> chain;
  if (have) chain.push_back(&current);
  for (size_t i = complete.size(); i-- > 0;) chain.push_back(&complete[i]);
  for (size_t i = 0; i + 1 < chain.size(); i++) {
    if (same_data(*chain[i], *chain[i + 1], offset)) continue;
    if (info)
      keep_info(c, *chain[i]);
    else
      keep_gci(c, target, *chain[i]);
  }
  if (storage::write_atomic(path, complete.front().data(), complete.front().size())) {
    note_recovery(c, "finished the interrupted save of " + target);
  } else {  // not lost: it becomes the newest backup
    log("card: could not finish the interrupted save of %s\n", storage::to_utf8(path).c_str());
    if (info)
      keep_info(c, complete.front());
    else
      keep_gci(c, target, complete.front());
  }
}

// Checks the card folder and repairs it from the backups, at every mount and at the start after a crash: finishes
// interrupted replacements (above), and replaces a damaged card.ini or .gci file by its newest intact backup (the
// damaged file is kept as *.bad). Without an intact backup a damaged file stays as it is (and the mount reports it
// as before). Call only while no replacement is pending (storage::wait_pending).
void recover(const Card& c) {
  std::error_code ec;
  if (!fs::is_directory(c.dir, ec)) return;
  const fs::path store = backup_store(c);
  backup::clean_store(store);

  std::map<std::string, std::vector<TempFile>> temps;  // by target
  std::vector<std::string> saves;
  for (const fs::directory_entry& de : fs::directory_iterator(c.dir, ec)) {
    std::error_code e2;
    if (!de.is_regular_file(e2)) continue;
    const std::string name = storage::to_utf8(de.path().filename());
    if (has_suffix(name, storage::kTempSuffix)) {
      TempFile t;
      t.path = de.path();
      t.time = de.last_write_time(e2);
      std::string target = name.substr(0, name.size() - std::strlen(storage::kTempSuffix));
      const size_t dot = target.rfind('.');
      if (!is_card_file(target) && dot != std::string::npos && dot + 1 < target.size() && target.size() - dot <= 19 &&
          target.find_first_not_of("0123456789", dot + 1) == std::string::npos) {
        t.n = std::strtoull(target.c_str() + dot + 1, nullptr, 10);
        target.resize(dot);
      }
      if (is_card_file(target))
        temps[target].push_back(t);
      else
        fs::remove(t.path, e2);
    } else if (has_suffix(name, ".gci")) {
      saves.push_back(name);
    }
  }
  for (auto& [target, list] : temps) {
    finish_interrupted(c, target, list);
    if (has_suffix(target, ".gci") && std::find(saves.begin(), saves.end(), target) == saves.end() &&
        fs::exists(c.dir / storage::from_utf8(target), ec))
      saves.push_back(target);
  }
  std::sort(saves.begin(), saves.end());

  const fs::path info = c.dir / kCardInfoFile;
  if (fs::exists(info, ec)) {
    std::vector<uint8_t> b;
    const bool readable = storage::read_all(info, b);
    if (!readable || !info_text_valid(std::string(b.begin(), b.end()))) {
      const char* why = readable ? "its settings are incomplete" : "it cannot be read";
      bool done = false;
      for (const backup::Version& v : backup::versions(store, kCardInfoFile)) {
        std::vector<uint8_t> vb;
        if (storage::read_all(v.path, vb) && info_text_valid(std::string(vb.begin(), vb.end()))) {
          done = restore(c, info, vb, v.path, why, false);
          break;
        }
      }
      if (!done) report_unrepaired(c, info, b, readable, false, why, false);
    }
  }

  for (const std::string& name : saves) {
    const fs::path path = c.dir / storage::from_utf8(name);
    std::vector<uint8_t> b;
    const char* why = "it cannot be read";
    const bool readable = storage::read_all(path, b);
    const SaveCheck r = readable ? check_gci(b, &why) : SaveCheck::kDamaged;
    if (readable && !damaged(r)) continue;
    const bool console = r == SaveCheck::kConsoleFile;
    // A save whose directory entry is intact is only replaced by a version of the same file.
    DirEntry e;
    const bool known = readable && gci_consistent(b, e);
    bool done = false;
    for (const backup::Version& v : backup::versions(store, name)) {
      std::vector<uint8_t> vb;
      DirEntry ve;
      if (!storage::read_all(v.path, vb) || damaged(check_gci(vb, nullptr))) continue;
      if (known && (!gci_consistent(vb, ve) || !same_file(ve, e))) continue;
      done = restore(c, path, vb, v.path, why, console);
      break;
    }
    if (!done) report_unrepaired(c, path, b, readable, known, why, console);
  }
}

// Loads the card folder. Returns READY, BROKEN (damaged card.ini or .gci files, or more files than
// fit: CARDCheck repairs), ENCODING (formatted with the other font encoding) or IOERROR.
s32 load(Card& c) {
  storage::wait_pending();  // deferred replacements (storage.h) land before the folder is read
  clear_contents(c);
  std::error_code ec;
  fs::create_directories(c.dir, ec);
  if (!fs::is_directory(c.dir, ec)) {
    log("card: cannot use the card folder %s\n", storage::to_utf8(c.dir).c_str());
    return CARD_RESULT_IOERROR;
  }
  recover(c);                              // interrupted replacements; damaged files that have an intact backup
  if (g_recovery_hook && have_events()) {  // the app tells the player (and may restore another backup) now
    g_hook_card = &c;
    g_recovery_hook();
    g_hook_card = nullptr;
    storage::wait_pending();  // a backup restored meanwhile is in the folder before it is read
  }
  std::vector<std::pair<int, std::string>> listed;
  const bool existed = read_info(c, listed);
  bool write_needed = false;
  if (!existed) {  // a new card (or a folder of .gci files copied from elsewhere)
    c.serial = new_serial(slot_of(c));
    c.info_valid = true;
    write_needed = true;
  }
  c.probe_mbit = c.size_mbit;

  // Collect the saves (recover() handled the temporary files of interrupted writes).
  std::vector<std::string> names;
  for (const fs::directory_entry& de : fs::directory_iterator(c.dir, ec)) {
    std::error_code e2;
    if (!de.is_regular_file(e2)) continue;
    const std::string name = storage::to_utf8(de.path().filename());
    if (has_suffix(name, ".gci")) names.push_back(name);
  }
  std::sort(names.begin(), names.end());
  std::vector<File> valid;
  for (const std::string& name : names) {
    File f;
    f.host = name;
    std::vector<uint8_t> bytes;
    bool ok = storage::read_all(host_path(c, name), bytes) && gci_consistent(bytes, f.ent);
    for (const File& other : valid) ok = ok && !same_file(other.ent, f.ent);
    if (!ok) {
      log("card: %s is not a valid save\n", name.c_str());
      c.bad.push_back(name);
      continue;
    }
    f.data.assign(bytes.begin() + kGciHeaderSize, bytes.end());
    f.used = true;
    valid.push_back(std::move(f));
  }
  // Directory slots: as listed in card.ini, the rest in the lowest free slots.
  std::vector<bool> placed(valid.size(), false);
  for (const auto& [slot, host] : listed) {
    if (c.files[slot].used) continue;
    for (size_t i = 0; i < valid.size(); i++)
      if (!placed[i] && storage::lower(valid[i].host) == storage::lower(host)) {
        c.files[slot] = std::move(valid[i]);
        placed[i] = true;
        break;
      }
  }
  for (size_t i = 0; i < valid.size(); i++) {
    if (placed[i]) continue;
    write_needed = true;
    int slot = 0;
    while (slot < CARD_MAX_FILE && c.files[slot].used) slot++;
    if (slot == CARD_MAX_FILE) {
      log("card: %s does not fit in the directory (127 files)\n", valid[i].host.c_str());
      c.bad.push_back(valid[i].host);
      continue;
    }
    c.files[slot] = std::move(valid[i]);
  }
  if (listed.size() !=
      static_cast<size_t>(std::count_if(c.files.begin(), c.files.end(), [](const File& f) { return f.used; })))
    write_needed = true;
  // Capacity.
  int used = 0;
  for (File& f : c.files) {
    if (!f.used) continue;
    if (used + f.ent.length > user_blocks(c.size_mbit)) {
      log("card: %s does not fit on the card\n", f.host.c_str());
      c.bad.push_back(f.host);
      f = File{};
      continue;
    }
    used += f.ent.length;
  }
  if (write_needed && c.info_valid && !write_info(c) && !existed) return CARD_RESULT_IOERROR;
  if (!c.info_valid || !c.bad.empty()) return CARD_RESULT_BROKEN;
  if (c.encoding != g_encode) return CARD_RESULT_ENCODING;
  return CARD_RESULT_READY;
}

// CARDCheck's repair: damaged or surplus .gci files are renamed to *.bad (never deleted), card.ini
// is rewritten. `written` = bytes the console would have rewritten (directory + allocation table).
s32 repair(Card& c, s32& written) {
  storage::wait_pending();
  int fixes = 0;
  for (const std::string& host : c.bad) {
    const fs::path from = host_path(c, host);
    const fs::path to = bad_name(from);
    std::error_code ec;
    fs::rename(from, to, ec);
    if (ec) return CARD_RESULT_IOERROR;
    log("card: %s moved aside as %s\n", host.c_str(), storage::to_utf8(to.filename()).c_str());
    fixes++;
  }
  c.bad.clear();
  if (!c.info_valid) {
    if (!c.serial) c.serial = new_serial(slot_of(c));
    c.info_valid = true;
    fixes++;
  }
  if (fixes && !write_info(c)) return CARD_RESULT_IOERROR;
  written = fixes ? 2 * kSector : 0;
  c.state = c.encoding == g_encode ? CARD_RESULT_READY : CARD_RESULT_ENCODING;
  return CARD_RESULT_READY;
}

int peek_size(const Card& c) {
  std::vector<storage::IniEntry> ini;
  if (storage::read_ini(c.dir / kCardInfoFile, ini))
    for (const storage::IniEntry& e : ini)
      if (e.section.empty() && e.key == "size_mbit" && valid_size(std::atoi(e.value.c_str())))
        return std::atoi(e.value.c_str());
  return g_new_card_mbit;
}

// ---- control block --------------------------------------------------------------------------------

bool resolve_slot(const std::string& value, fs::path& out) {
  const std::string v = storage::trim(value);
  if (v.empty() || storage::lower(v) == "none") return false;
  fs::path p = storage::from_utf8(v);
  if (p.is_relative()) {
    if (options().save_dir.empty()) return false;
    p = storage::from_utf8(options().save_dir) / p;
  }
  out = p;
  return true;
}

void load_slots() {
  std::string slot[CARD_NUM_CHANS] = {"card_a", "card_b"};
  g_new_card_mbit = kDefaultSizeMbit;
  backup::set_count(backup::kDefaultCount);
  const std::string& save = options().save_dir;
  if (save.empty()) {
    log("card: no save folder: both memory card slots are empty\n");
    slot[0] = slot[1] = "none";
  } else {
    const fs::path ini_path = storage::from_utf8(save) / kSlotsFile;
    std::vector<storage::IniEntry> ini;
    if (storage::read_ini(ini_path, ini)) {
      for (const storage::IniEntry& e : ini) {
        if (e.key == "slot_a")
          slot[0] = e.value;
        else if (e.key == "slot_b")
          slot[1] = e.value;
        else if (e.key == "new_card_size_mbit" && valid_size(std::atoi(e.value.c_str())))
          g_new_card_mbit = std::atoi(e.value.c_str());
        else if (e.key == "backup_count" && !e.value.empty() &&
                 e.value.find_first_not_of("0123456789") == std::string::npos)
          backup::set_count(std::atoi(e.value.substr(0, 4).c_str()));
      }
    } else {
      std::string t;
      t += "; Project Zero: memory card slots. Each card is a folder of .gci saves (standard GCI\n";
      t += "; files, interchangeable with other GameCube tools). Folders are relative to this file's\n";
      t += "; folder or absolute; \"none\" = empty slot. A new folder is a new, formatted card.\n";
      t += "slot_a = card_a\n";
      t += "slot_b = card_b\n";
      t += "; size of new cards in megabits: 4 (59 blocks), 8 (123), 16 (251), 32 (507), 64 (1019), 128 (2043)\n";
      t += "new_card_size_mbit = 16\n";
      t += "; previous versions of each save and of card.ini kept in the folder \"backups\" (0 = none); a damaged\n";
      t += "; save is replaced by its newest intact version (docs/INPUT_AND_SAVES.md)\n";
      t += "backup_count = " + std::to_string(backup::kDefaultCount) + "\n";
      std::error_code ec;
      fs::create_directories(storage::from_utf8(save), ec);
      if (!storage::write_atomic(ini_path, t)) log("card: could not write %s\n", storage::to_utf8(ini_path).c_str());
    }
  }
  for (int chan = 0; chan < CARD_NUM_CHANS; chan++) {
    Card& c = g_card[chan];
    c.inserted = resolve_slot(slot[chan], c.dir);
    c.probe_mbit = 0;
  }
}

bool valid_chan(s32 chan) { return g_initialized && chan >= 0 && chan < CARD_NUM_CHANS; }

void do_unmount(Card& c, s32 result) {
  c.attached = false;
  c.result = result;
  c.state = CARD_RESULT_NOCARD;
  c.generation++;
  clear_contents(c);
}

// The console's __CARDGetControlBlock: claims the slot for one operation.
s32 get_block(s32 chan, Card*& out) {
  if (!valid_chan(chan)) return CARD_RESULT_FATAL_ERROR;
  Card& c = g_card[chan];
  if (!c.attached) return CARD_RESULT_NOCARD;
  if (c.result == CARD_RESULT_BUSY) return CARD_RESULT_BUSY;
  c.result = CARD_RESULT_BUSY;
  out = &c;
  return CARD_RESULT_READY;
}

// __CARDPutControlBlock: ends an operation that completes synchronously.
s32 put(Card& c, s32 result) {
  c.result = result;
  return result;
}

// Ends an operation whose work is done: synchronously, or at the next safe point (async), where
// the result becomes visible and the callback runs.
s32 complete(s32 chan, s32 result, CARDCallback callback, bool async) {
  Card& c = g_card[chan];
  if (!async) return put(c, result);
  const uint32_t gen = c.generation;
  post_event([chan, result, callback, gen] {
    Card& card = g_card[chan];
    if (card.generation != gen) {  // the card was pulled meanwhile
      if (callback) callback(chan, CARD_RESULT_NOCARD);
      return;
    }
    card.result = result;
    if (callback) callback(chan, result);
  });
  return CARD_RESULT_READY;
}

// __CARDSeek: validates a file transfer.
s32 seek(CARDFileInfo* fi, s32 length, s32 offset, Card*& out) {
  Card* c = nullptr;
  const s32 r = get_block(fi->chan, c);
  if (r < 0) return r;
  if (fi->fileNo < 0 || fi->fileNo >= CARD_MAX_FILE) return put(*c, CARD_RESULT_FATAL_ERROR);
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  const File& f = c->files[fi->fileNo];
  if (!f.used) return put(*c, CARD_RESULT_NOFILE);
  const s64 size = s64(f.ent.length) * kSector;
  if (length < 0 || offset < 0 || offset >= size || s64(offset) + length > size) return put(*c, CARD_RESULT_LIMIT);
  fi->offset = offset;
  fi->length = length;
  out = c;
  return CARD_RESULT_READY;
}

// ---- operations (async = completion at the next safe point) -----------------------------------------

s32 mount(s32 chan, CARDCallback detach, CARDCallback attach, bool async) {
  if (!valid_chan(chan)) return CARD_RESULT_FATAL_ERROR;
  Card& c = g_card[chan];
  if (c.result == CARD_RESULT_BUSY) return CARD_RESULT_BUSY;
  c.detach_callback = detach;
  if (!c.inserted) {
    c.attached = false;
    c.result = CARD_RESULT_NOCARD;
    return CARD_RESULT_NOCARD;
  }
  c.result = CARD_RESULT_BUSY;
  c.attached = true;
  const s32 r = load(c);
  c.xferred += CARD_NUM_SYSTEM_BLOCK * kSector;
  if (r == CARD_RESULT_READY || r == CARD_RESULT_BROKEN || r == CARD_RESULT_ENCODING) {
    c.state = r;
  } else {
    clear_contents(c);
    c.attached = false;
    c.state = CARD_RESULT_NOCARD;
  }
  return complete(chan, r, attach, async);
}

s32 check(s32 chan, s32* xferBytes, CARDCallback callback, bool async) {
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  s32 written = 0;
  if (c->state == CARD_RESULT_BROKEN) r = repair(*c, written);
  if (r == CARD_RESULT_READY) r = c->state;
  if (xferBytes) *xferBytes = written;
  c->xferred += written;
  return complete(chan, r, callback, async);
}

s32 format(s32 chan, CARDCallback callback, bool async) {
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return r;
  std::error_code ec;
  storage::wait_pending();
  fs::create_directories(c->dir, ec);
  bool ok = true;
  for (const fs::directory_entry& de : fs::directory_iterator(c->dir, ec)) {
    std::error_code e2;
    if (de.is_regular_file(e2) && has_suffix(storage::to_utf8(de.path().filename()), ".gci")) {
      std::vector<uint8_t> bytes;  // its last version becomes a backup
      if (storage::read_all(de.path(), bytes)) keep_gci(*c, storage::to_utf8(de.path().filename()), bytes);
      fs::remove(de.path(), e2);
      ok = ok && !e2;
    }
  }
  clear_contents(*c);
  if (!valid_size(c->size_mbit)) c->size_mbit = g_new_card_mbit;
  c->serial = new_serial(slot_of(*c));
  c->encoding = g_encode;
  c->info_valid = true;
  c->probe_mbit = c->size_mbit;
  ok = ok && !ec && write_info(*c);
  c->state = ok ? CARD_RESULT_READY : CARD_RESULT_BROKEN;
  c->xferred += CARD_NUM_SYSTEM_BLOCK * kSector;
  return complete(chan, ok ? CARD_RESULT_READY : CARD_RESULT_IOERROR, callback, async);
}

s32 create(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo, CARDCallback callback, bool async) {
  if (!fileName || !fileInfo) return CARD_RESULT_FATAL_ERROR;
  if (std::strlen(fileName) > CARD_FILENAME_MAX) return CARD_RESULT_NAMETOOLONG;
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (size == 0 || size % kSector) return put(*c, CARD_RESULT_FATAL_ERROR);
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  int free_no = -1;
  for (int i = 0; i < CARD_MAX_FILE; i++) {
    const File& f = c->files[i];
    if (!f.used) {
      if (free_no < 0) free_no = i;
    } else if (access(*c, f) == CARD_RESULT_READY && same_name(f.ent, fileName)) {
      return put(*c, CARD_RESULT_EXIST);
    }
  }
  if (free_no < 0) return put(*c, CARD_RESULT_NOENT);
  const u32 blocks = size / kSector;
  if (blocks > static_cast<u32>(user_blocks(c->size_mbit) - used_blocks(*c))) return put(*c, CARD_RESULT_INSSPACE);

  File f;
  std::memcpy(f.ent.gameName, c->disk_id.gameName, 4);
  std::memcpy(f.ent.company, c->disk_id.company, 2);
  std::strncpy(f.ent.fileName, fileName, CARD_FILENAME_MAX);
  f.ent.length = static_cast<u16>(blocks);
  f.ent.permission = CARD_ATTR_PUBLIC;
  f.ent.iconSpeed = CARD_STAT_SPEED_FAST;  // icon 0: fast, the library's default
  f.ent.time = card_time();
  f.ent.startBlock = alloc_start(*c, static_cast<int>(blocks));
  f.data.assign(size, 0);
  f.host = unique_host(*c, f.ent, -1);
  f.used = true;
  if (!persist(*c, f)) return complete(chan, CARD_RESULT_IOERROR, callback, async);
  c->files[free_no] = std::move(f);
  write_info(*c);  // best effort: an unlisted save gets a free slot at the next mount
  fileInfo->chan = chan;
  fileInfo->fileNo = free_no;
  fileInfo->offset = 0;
  fileInfo->length = 0;
  fileInfo->iBlock = c->files[free_no].ent.startBlock;
  c->xferred += 2 * kSector;
  return complete(chan, CARD_RESULT_READY, callback, async);
}

s32 read(CARDFileInfo* fi, void* addr, s32 length, s32 offset, CARDCallback callback, bool async) {
  if (!fi || length < 0 || offset < 0 || length % CARD_READ_SIZE || offset % CARD_READ_SIZE)
    return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  s32 r = seek(fi, length, offset, c);
  if (r < 0) return r;
  const File& f = c->files[fi->fileNo];
  r = readable(*c, f);
  if (r < 0) return put(*c, r);
  if (length) std::memcpy(addr, f.data.data() + offset, static_cast<size_t>(length));
  fi->offset = offset + length;
  fi->length = 0;
  c->xferred += length;
  return complete(fi->chan, CARD_RESULT_READY, callback, async);
}

s32 write(CARDFileInfo* fi, const void* addr, s32 length, s32 offset, CARDCallback callback, bool async) {
  if (!fi) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  s32 r = seek(fi, length, offset, c);
  if (r < 0) return r;
  if (offset % kSector || length % kSector) return put(*c, CARD_RESULT_FATAL_ERROR);
  File& f = c->files[fi->fileNo];
  r = access(*c, f);
  if (r < 0) return put(*c, r);
  // The version this write replaces becomes a backup if the data changes (a time stamp alone is no new version).
  if (length && backup::count() > 0 && std::memcmp(f.data.data() + offset, addr, static_cast<size_t>(length)) != 0)
    keep_gci(*c, f.host, file_image(f));
  const std::vector<uint8_t> old(f.data.begin() + offset, f.data.begin() + offset + length);
  const u32 old_time = f.ent.time;
  if (length) std::memcpy(f.data.data() + offset, addr, static_cast<size_t>(length));
  f.ent.time = card_time();
  if (!persist(*c, f)) {
    std::copy(old.begin(), old.end(), f.data.begin() + offset);
    f.ent.time = old_time;
    return complete(fi->chan, CARD_RESULT_IOERROR, callback, async);
  }
  fi->offset = offset + length;
  fi->length = 0;
  c->xferred += length + kSector;  // data + directory update
  return complete(fi->chan, CARD_RESULT_READY, callback, async);
}

s32 remove_file(s32 chan, Card& c, int no, CARDCallback callback, bool async) {
  storage::wait_pending();                                 // a queued replacement must not bring the file back
  keep_gci(c, c.files[no].host, file_image(c.files[no]));  // its last version becomes a backup
  std::error_code ec;
  fs::remove(host_path(c, c.files[no].host), ec);
  if (ec) return complete(chan, CARD_RESULT_IOERROR, callback, async);
  c.files[no] = File{};
  write_info(c);  // best effort: a listed file that is gone is dropped at the next mount
  c.xferred += 2 * kSector;
  return complete(chan, CARD_RESULT_READY, callback, async);
}

s32 fast_delete(s32 chan, s32 fileNo, CARDCallback callback, bool async) {
  if (fileNo < 0 || fileNo >= CARD_MAX_FILE) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  r = access(*c, c->files[fileNo]);
  if (r < 0) return put(*c, r);
  return remove_file(chan, *c, fileNo, callback, async);
}

s32 delete_named(s32 chan, const char* fileName, CARDCallback callback, bool async) {
  if (!fileName) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  const int no = find_file(*c, fileName);
  if (no < 0) return put(*c, CARD_RESULT_NOFILE);
  return remove_file(chan, *c, no, callback, async);
}

s32 rename(s32 chan, const char* oldName, const char* newName, CARDCallback callback, bool async) {
  if (!oldName || !newName || static_cast<u8>(oldName[0]) == 0xFF || static_cast<u8>(newName[0]) == 0xFF)
    return CARD_RESULT_FATAL_ERROR;
  if (std::strlen(newName) > CARD_FILENAME_MAX) return CARD_RESULT_NAMETOOLONG;
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  int old_no = -1, new_no = -1;
  for (int i = 0; i < CARD_MAX_FILE; i++) {
    const File& f = c->files[i];
    if (access(*c, f) != CARD_RESULT_READY) continue;  // only this game's files
    if (same_name(f.ent, oldName)) old_no = i;
    if (same_name(f.ent, newName)) new_no = i;
  }
  if (old_no < 0) return put(*c, CARD_RESULT_NOFILE);
  if (new_no >= 0) return put(*c, CARD_RESULT_EXIST);
  File& f = c->files[old_no];
  const DirEntry backup = f.ent;
  std::memset(f.ent.fileName, 0, sizeof f.ent.fileName);
  std::strncpy(f.ent.fileName, newName, CARD_FILENAME_MAX);
  f.ent.time = card_time();
  // Rename the host file first, then rewrite its header: a crash in between leaves one file with
  // the old name inside (the rename did not happen), never two copies.
  const std::string old_host = f.host;
  const std::string new_host = unique_host(*c, f.ent, old_no);
  if (new_host != old_host) {
    std::error_code ec;
    storage::wait_pending();
    fs::rename(host_path(*c, old_host), host_path(*c, new_host), ec);
    if (!ec) f.host = new_host;
  }
  if (!persist(*c, f)) {
    f.ent = backup;
    return complete(chan, CARD_RESULT_IOERROR, callback, async);
  }
  if (f.host != old_host) write_info(*c);
  c->xferred += kSector;
  return complete(chan, CARD_RESULT_READY, callback, async);
}

s32 set_status(s32 chan, s32 fileNo, CARDStat* stat, CARDCallback callback, bool async) {
  if (fileNo < 0 || fileNo >= CARD_MAX_FILE || !stat ||
      (stat->iconAddr != 0xFFFFFFFFu && stat->iconAddr >= CARD_READ_SIZE) ||
      (stat->commentAddr != 0xFFFFFFFFu && stat->commentAddr % kSector > static_cast<u32>(kSector - CARD_COMMENT_SIZE)))
    return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  File& f = c->files[fileNo];
  r = access(*c, f);
  if (r < 0) return put(*c, r);
  const DirEntry backup = f.ent;
  f.ent.bannerFormat = stat->bannerFormat;
  f.ent.iconAddr = stat->iconAddr;
  f.ent.iconFormat = stat->iconFormat;
  f.ent.iconSpeed = stat->iconSpeed;
  f.ent.commentAddr = stat->commentAddr;
  compute_icon_offsets(f.ent, stat);
  if (f.ent.iconAddr == 0xFFFFFFFFu)
    f.ent.iconSpeed = static_cast<u16>((f.ent.iconSpeed & ~CARD_STAT_SPEED_MASK) | CARD_STAT_SPEED_FAST);
  f.ent.time = card_time();
  if (!persist(*c, f)) {
    f.ent = backup;
    return complete(chan, CARD_RESULT_IOERROR, callback, async);
  }
  c->xferred += kSector;
  return complete(chan, CARD_RESULT_READY, callback, async);
}

s32 set_attributes(s32 chan, s32 fileNo, u8 attr, CARDCallback callback, bool async) {
  if (fileNo < 0 || fileNo >= CARD_MAX_FILE) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  File& f = c->files[fileNo];
  r = access(*c, f);
  if (r < 0) return put(*c, r);
  if (f.ent.permission != attr) {
    const u8 old = f.ent.permission;
    f.ent.permission = attr;
    if (!persist(*c, f)) {
      f.ent.permission = old;
      return complete(chan, CARD_RESULT_IOERROR, callback, async);
    }
    c->xferred += kSector;
  }
  return complete(chan, CARD_RESULT_READY, callback, async);
}

// ---- diagnostics: the operations and their results (set_op_observer) -----------------------------------

OpObserver g_op_observer = nullptr;
// The asynchronous operation of each channel waiting for its result (one at a time per channel, as on the console).
struct PendingOp {
  const char* op = nullptr;
  std::string file;
  s32 bytes = 0;
  CARDCallback user = nullptr;
};
PendingOp g_pending_op[CARD_NUM_CHANS];

std::string file_label(s32 chan, s32 file_no) {
  if (!valid_chan(chan) || file_no < 0 || file_no >= CARD_MAX_FILE || !g_card[chan].files[file_no].used) return "?";
  const char* name = g_card[chan].files[file_no].ent.fileName;
  return std::string(name, strnlen(name, CARD_FILENAME_MAX));
}

s32 note(const char* op, s32 chan, const std::string& file, s32 bytes, s32 result) {
  if (g_op_observer) g_op_observer(op, chan, file.c_str(), bytes, result);
  return result;
}

// The callback given to asynchronous operations while an observer listens: notes the result, then calls the game's.
void note_done(s32 chan, s32 result) {
  if (chan < 0 || chan >= CARD_NUM_CHANS) return;
  const PendingOp p = g_pending_op[chan];
  g_pending_op[chan] = PendingOp{};
  if (p.op) note(p.op, chan, p.file, p.bytes, result);
  if (p.user) p.user(chan, result);
}

// Starts an asynchronous operation (`start(callback)`); its result is noted when it reaches the game, or at once when
// the operation did not start.
template <class Start>
s32 note_async(const char* op, s32 chan, const std::string& file, s32 bytes, CARDCallback user, Start start) {
  if (!g_op_observer || chan < 0 || chan >= CARD_NUM_CHANS) return start(user);
  g_pending_op[chan] = PendingOp{op, file, bytes, user};
  const s32 r = start(&note_done);
  if (r != CARD_RESULT_READY) {  // not started: no callback comes
    g_pending_op[chan] = PendingOp{};
    note(op, chan, file, bytes, r);
  }
  return r;
}

}  // namespace

void set_op_observer(OpObserver fn) { g_op_observer = fn; }

// ---- GCI format ------------------------------------------------------------------------------------

void encode_header(const DirEntry& e, uint8_t out[kGciHeaderSize]) {
  std::memcpy(out + 0x00, e.gameName, 4);
  std::memcpy(out + 0x04, e.company, 2);
  out[0x06] = e.pad0;
  out[0x07] = e.bannerFormat;
  std::memcpy(out + 0x08, e.fileName, CARD_FILENAME_MAX);
  put32(out + 0x28, e.time);
  put32(out + 0x2C, e.iconAddr);
  put16(out + 0x30, e.iconFormat);
  put16(out + 0x32, e.iconSpeed);
  out[0x34] = e.permission;
  out[0x35] = e.copyTimes;
  put16(out + 0x36, e.startBlock);
  put16(out + 0x38, e.length);
  put16(out + 0x3A, e.pad1);
  put32(out + 0x3C, e.commentAddr);
}

DirEntry decode_header(const uint8_t in[kGciHeaderSize]) {
  DirEntry e;
  std::memcpy(e.gameName, in + 0x00, 4);
  std::memcpy(e.company, in + 0x04, 2);
  e.pad0 = in[0x06];
  e.bannerFormat = in[0x07];
  std::memcpy(e.fileName, in + 0x08, CARD_FILENAME_MAX);
  e.time = get32(in + 0x28);
  e.iconAddr = get32(in + 0x2C);
  e.iconFormat = get16(in + 0x30);
  e.iconSpeed = get16(in + 0x32);
  e.permission = in[0x34];
  e.copyTimes = in[0x35];
  e.startBlock = get16(in + 0x36);
  e.length = get16(in + 0x38);
  e.pad1 = get16(in + 0x3A);
  e.commentAddr = get32(in + 0x3C);
  return e;
}

std::string host_file_name(const DirEntry& e) {
  auto clean = [](u8 ch) -> char {
    const bool ok = ch >= 0x20 && ch < 0x7F &&
                    ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                     std::strchr(" -_.()[]+!&',", ch));
    return ok ? static_cast<char>(ch) : '_';
  };
  std::string s;
  for (u8 ch : e.company) s += clean(ch);
  s += '-';
  for (u8 ch : e.gameName) s += clean(ch);
  s += '-';
  size_t n = 0;
  while (n < CARD_FILENAME_MAX && e.fileName[n]) s += clean(static_cast<u8>(e.fileName[n++]));
  if (n == 0) s += '_';
  return s + ".gci";
}

int user_blocks(int size_mbit) { return size_mbit * 16 - CARD_NUM_SYSTEM_BLOCK; }

void compute_icon_offsets(DirEntry& e, CARDStat* stat) {
  u32 offset = e.iconAddr;
  if (offset == 0xFFFFFFFFu) {
    e.bannerFormat = 0;
    e.iconFormat = 0;
    e.iconSpeed = 0;
    offset = 0;
  }
  switch (e.bannerFormat & CARD_STAT_BANNER_MASK) {
    case CARD_STAT_BANNER_C8:
      stat->offsetBanner = offset;
      offset += CARD_BANNER_WIDTH * CARD_BANNER_HEIGHT;
      stat->offsetBannerTlut = offset;
      offset += 2 * 256;
      break;
    case CARD_STAT_BANNER_RGB5A3:
      stat->offsetBanner = offset;
      offset += 2 * CARD_BANNER_WIDTH * CARD_BANNER_HEIGHT;
      stat->offsetBannerTlut = 0xFFFFFFFFu;
      break;
    default:
      stat->offsetBanner = 0xFFFFFFFFu;
      stat->offsetBannerTlut = 0xFFFFFFFFu;
      break;
  }
  bool icon_tlut = false;
  for (int i = 0; i < CARD_ICON_MAX; i++) {
    switch ((e.iconFormat >> (2 * i)) & CARD_STAT_ICON_MASK) {
      case CARD_STAT_ICON_C8:
        stat->offsetIcon[i] = offset;
        offset += CARD_ICON_WIDTH * CARD_ICON_HEIGHT;
        icon_tlut = true;
        break;
      case CARD_STAT_ICON_RGB5A3:
        stat->offsetIcon[i] = offset;
        offset += 2 * CARD_ICON_WIDTH * CARD_ICON_HEIGHT;
        break;
      default:
        stat->offsetIcon[i] = 0xFFFFFFFFu;
        break;
    }
  }
  if (icon_tlut) {
    stat->offsetIconTlut = offset;
    offset += 2 * 256;
  } else {
    stat->offsetIconTlut = 0xFFFFFFFFu;
  }
  stat->offsetData = offset;
}

// ---- slots / tests --------------------------------------------------------------------------------

void set_slot_folder(s32 chan, const std::string& folder) {
  if (chan < 0 || chan >= CARD_NUM_CHANS) return;
  Card& c = g_card[chan];
  const bool was_attached = c.attached;
  if (was_attached) do_unmount(c, CARD_RESULT_NOCARD);
  c.inserted = resolve_slot(folder, c.dir);
  c.probe_mbit = 0;
  if (was_attached && c.detach_callback) {
    const CARDCallback cb = c.detach_callback;
    post_event([chan, cb] { cb(chan, CARD_RESULT_NOCARD); });
  }
}

std::string slot_folder(s32 chan) {
  if (chan < 0 || chan >= CARD_NUM_CHANS || !g_card[chan].inserted) return "";
  return storage::to_utf8(g_card[chan].dir);
}

bool load_slot_settings(const std::string& save_dir, SlotSettings& s) {
  std::vector<storage::IniEntry> ini;
  if (save_dir.empty() || !storage::read_ini(storage::from_utf8(save_dir) / kSlotsFile, ini)) return false;
  for (const storage::IniEntry& e : ini) {  // as load_slots
    const bool digits = !e.value.empty() && e.value.find_first_not_of("0123456789") == std::string::npos;
    if (e.key == "slot_a")
      s.slot[0] = e.value;
    else if (e.key == "slot_b")
      s.slot[1] = e.value;
    else if (e.key == "new_card_size_mbit" && valid_size(std::atoi(e.value.c_str())))
      s.new_card_size_mbit = std::atoi(e.value.c_str());
    else if (e.key == "backup_count" && digits)
      s.backup_count = std::clamp(std::atoi(e.value.substr(0, 4).c_str()), 0, backup::kMaxCount);
  }
  return true;
}

std::string slot_settings_text(const SlotSettings& s) {
  const SlotSettings defaults;
  auto folder = [&](int chan) {
    const std::string v = storage::trim(s.slot[chan]);
    return v.empty() ? std::string("none") : v;
  };
  const int mbit = valid_size(s.new_card_size_mbit) ? s.new_card_size_mbit : defaults.new_card_size_mbit;
  const int backups = s.backup_count >= 0 && s.backup_count <= backup::kMaxCount ? s.backup_count : defaults.backup_count;
  std::string t;
  t += "; Project Zero: memory card slots. Each card is a folder of .gci saves (standard GCI\n";
  t += "; files, interchangeable with other GameCube tools). Folders are relative to this file's\n";
  t += "; folder or absolute; \"none\" = empty slot. A new folder is a new, formatted card.\n";
  t += "slot_a = " + folder(0) + "\n";
  t += "slot_b = " + folder(1) + "\n";
  t += "; size of new cards in megabits: 4 (59 blocks), 8 (123), 16 (251), 32 (507), 64 (1019), 128 (2043)\n";
  t += "new_card_size_mbit = " + std::to_string(mbit) + "\n";
  t += "; previous versions of each save and of card.ini kept in the folder \"backups\" (0 = none); a damaged\n";
  t += "; save is replaced by its newest intact version (docs/INPUT_AND_SAVES.md)\n";
  t += "backup_count = " + std::to_string(backups) + "\n";
  return t;
}

bool save_slot_settings(const std::string& save_dir, const SlotSettings& s) {
  if (save_dir.empty()) return false;
  const std::string t = slot_settings_text(s);
  std::error_code ec;
  fs::create_directories(storage::from_utf8(save_dir), ec);
  return storage::write_atomic(storage::from_utf8(save_dir) / kSlotsFile, t);
}

void shutdown() {
  for (Card& c : g_card) {
    const uint32_t gen = c.generation + 1;
    c = Card{};
    c.generation = gen;
  }
  g_encode = CARD_ENCODE_ANSI;
  g_initialized = false;
  backup::forget();
  storage::release_session_lock();
  take_recovery_events();
  g_reported.clear();
}

void set_save_check(SaveCheckFn check) { g_check = check; }

std::vector<std::string> recovery_messages() { return g_recovery; }

bool begin_session() {
  const std::string& save = options().save_dir;
  if (save.empty()) return false;
  const fs::path mark = storage::from_utf8(save) / kSessionMark;
  storage::release_session_lock();  // a session of this process (tests) is no other program
  if (storage::session_lock_held_elsewhere(mark)) {
    log("card: another program uses the save folder %s: its saves are not checked\n", save.c_str());
    return false;
  }
  std::error_code ec;
  const bool crashed = fs::exists(mark, ec);
  fs::create_directories(mark.parent_path(), ec);
  storage::write_atomic(mark,
                        std::string("; Project Zero is running (or it crashed). Removed at a normal exit; if it\n"
                                    "; is still here at the next start, the saves are checked and repaired from the\n"
                                    "; backups (docs/INPUT_AND_SAVES.md).\n"));
  storage::wait_pending();
  if (!storage::hold_session_lock(mark)) log("card: cannot lock %s\n", storage::to_utf8(mark).c_str());
  static bool registered = false;
  if (!registered) {
    registered = true;
    std::atexit(end_session);
  }
  if (crashed) {
    log("card: the previous session did not end normally: checking the saves\n");
    if (!g_initialized) load_slots();
    g_at_start = true;
    for (const Card& c : g_card)
      if (c.inserted) recover(c);
    g_at_start = false;
  }
  return crashed;
}

void end_session() {
  const std::string& save = options().save_dir;
  if (save.empty()) return;
  storage::wait_pending();  // the saves are on the disk before the mark goes
  const fs::path mark = storage::from_utf8(save) / kSessionMark;
  if (!storage::holding_session_lock() && storage::session_lock_held_elsewhere(mark)) return;  // another program's
  storage::release_session_lock();
  std::error_code ec;
  fs::remove(mark, ec);
}

bool session_running_elsewhere() {
  const std::string& save = options().save_dir;
  if (save.empty() || storage::holding_session_lock()) return false;
  return storage::session_lock_held_elsewhere(storage::from_utf8(save) / kSessionMark);
}

// ---- damaged saves: notices, backups by choice ---------------------------------------------------------------

std::vector<RecoveryEvent> take_recovery_events() {
  std::lock_guard<std::mutex> lock(g_events_mutex);
  std::vector<RecoveryEvent> out;
  out.swap(g_events);
  return out;
}

void set_recovery_hook(void (*hook)()) { g_recovery_hook = hook; }

void set_save_describer(DescribeFn describe) { g_describe = describe; }

std::string card_label(int slot, const std::string& card_dir) {
  if (slot == 0) return "memory card A";
  if (slot == 1) return "memory card B";
  return "the memory card in " + card_dir;
}

std::string format_card_time(uint32_t t) {
  if (t == 0) return "";
  // days since 1970-01-01 -> civil date (H. Hinnant's algorithm); the stamp counts local time from 2000-01-01
  const int64_t z = static_cast<int64_t>(t / 86400) + 10957 + 719468;
  const int64_t era = z / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  const int64_t d = doy - (153 * mp + 2) / 5 + 1;
  const int64_t m = mp < 10 ? mp + 3 : mp - 9;
  const int64_t y = yoe + era * 400 + (m <= 2 ? 1 : 0);
  const uint32_t sec = t % 86400;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02u:%02u", static_cast<int>(y), static_cast<int>(m),
                static_cast<int>(d), static_cast<unsigned>(sec / 3600), static_cast<unsigned>(sec / 60 % 60));
  return buf;
}

namespace {

// The card of a folder in a slot (or a stand-in with that folder: backup_store() and slot_of() need only the folder).
const Card& card_of(const fs::path& dir, Card& standin) {
  for (const Card& c : g_card) {
    std::error_code ec;
    if (c.inserted && (c.dir == dir || fs::equivalent(c.dir, dir, ec))) return c;
  }
  standin.dir = dir;
  return standin;
}

// "<company>-<game>-<file name>.gci" (host_file_name) back to a directory entry, for words about a file whose own
// entry is unreadable (characters host_file_name replaced stay '_').
bool entry_from_host_name(const std::string& host, DirEntry& e) {
  if (!has_suffix(host, ".gci") || host.size() < 2 + 1 + 4 + 1 + 1 + 4 || host[2] != '-' || host[7] != '-')
    return false;
  e = DirEntry{};
  std::memcpy(e.company, host.data(), 2);
  std::memcpy(e.gameName, host.data() + 3, 4);
  std::string name = host.substr(8, host.size() - 8 - 4);
  const size_t tilde = name.rfind('~');  // unique_host's "~2" for a second file of the same name
  if (tilde != std::string::npos && tilde + 1 < name.size() &&
      name.find_first_not_of("0123456789", tilde + 1) == std::string::npos)
    name.resize(tilde);
  std::memcpy(e.fileName, name.data(), std::min(name.size(), sizeof e.fileName));
  return !name.empty();
}

std::string describe_bytes(const std::vector<uint8_t>& b, bool whole_entry_needed) {
  if (!g_describe || b.size() < kGciHeaderSize) return "";
  DirEntry e;
  if (whole_entry_needed) {
    if (!gci_consistent(b, e)) return "";
  } else {
    e = decode_header(b.data());
    if (e.gameName[0] == 0xFF || e.fileName[0] == '\0' || static_cast<u8>(e.fileName[0]) == 0xFF) return "";
  }
  return g_describe(e, b.data() + kGciHeaderSize, b.size() - kGciHeaderSize);
}

// Size of a card folder in blocks for files (card.ini's size_mbit, else the size of new cards).
int card_capacity(const fs::path& dir) {
  std::vector<storage::IniEntry> ini;
  if (storage::read_ini(dir / kCardInfoFile, ini))
    for (const storage::IniEntry& e : ini)
      if (e.section.empty() && e.key == "size_mbit" && valid_size(std::atoi(e.value.c_str())))
        return user_blocks(std::atoi(e.value.c_str()));
  return user_blocks(g_new_card_mbit);
}

}  // namespace

std::string describe_file(const std::string& card_dir, const std::string& file) {
  if (storage::lower(file) == kCardInfoFile) return "the memory card's own settings (card.ini)";
  const fs::path dir = storage::from_utf8(card_dir);
  std::vector<uint8_t> b;
  std::string words;
  std::error_code ec;
  if (fs::exists(dir / storage::from_utf8(file), ec) && storage::read_all(dir / storage::from_utf8(file), b))
    words = describe_bytes(b, false);
  if (words.empty()) {
    Card standin;
    for (const backup::Version& v : backup::versions(backup_store(card_of(dir, standin)), file)) {
      if (storage::read_all(v.path, b)) words = describe_bytes(b, true);
      if (!words.empty()) break;
    }
  }
  DirEntry e;
  const bool named = entry_from_host_name(file, e);
  if (words.empty() && named && g_describe) words = g_describe(e, nullptr, 0);
  if (words.empty()) {
    std::string name = named ? std::string(e.fileName, strnlen(e.fileName, sizeof e.fileName)) : file;
    words = "the save \"" + name + "\"";
  }
  return words;
}

SaveBackups backups_of(const std::string& card_dir, const std::string& file) {
  storage::wait_pending();
  const fs::path dir = storage::from_utf8(card_dir);
  Card standin;
  const Card& c = card_of(dir, standin);
  SaveBackups sb;
  sb.slot = slot_of(c);
  sb.card_dir = card_dir;
  sb.backup_dir = storage::to_utf8(backup_store(c));
  sb.file = file;
  std::vector<uint8_t> live;
  std::error_code ec;
  const fs::path path = dir / storage::from_utf8(file);
  sb.present = fs::exists(path, ec) && storage::read_all(path, live);
  DirEntry e;
  if (sb.present && gci_consistent(live, e)) sb.time = e.time;
  for (const backup::Version& v : backup::versions(backup_store(c), file)) {
    SaveVersion sv;
    sv.path = storage::to_utf8(v.path);
    std::vector<uint8_t> b;
    if (!storage::read_all(v.path, b)) continue;
    sv.size = b.size();
    sv.damaged = damaged(check_gci(b, nullptr));
    if (!sv.damaged && gci_consistent(b, e)) sv.time = e.time;
    sv.current = sb.present && same_data(b, live, kGciHeaderSize);
    sb.versions.push_back(std::move(sv));
  }
  return sb;
}

std::vector<SaveBackups> saves_with_backups() {
  if (!g_initialized) load_slots();
  storage::wait_pending();
  std::vector<SaveBackups> out;
  std::vector<fs::path> seen;
  for (const Card& c : g_card) {
    std::error_code ec;
    if (!c.inserted || std::find(seen.begin(), seen.end(), c.dir) != seen.end()) continue;
    seen.push_back(c.dir);
    std::vector<std::string> names;
    for (const fs::directory_entry& de : fs::directory_iterator(backup_store(c), ec)) {
      std::error_code e2;
      const std::string name = storage::to_utf8(de.path().filename());
      if (de.is_directory(e2) && has_suffix(name, ".gci")) names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
      SaveBackups sb = backups_of(storage::to_utf8(c.dir), name);
      if (!sb.versions.empty()) out.push_back(std::move(sb));
    }
  }
  return out;
}

bool restore_version(const std::string& card_dir, const std::string& file, const std::string& version,
                     std::string& error) {
  storage::wait_pending();
  const fs::path dir = storage::from_utf8(card_dir);
  Card standin;
  const Card& c = card_of(dir, standin);
  if (c.attached && &c != g_hook_card) {
    error = "The game is using " + card_label(slot_of(c), card_dir) +
            " right now. Close the game and use \"Restore a save backup\" (ProjectZero --restore-saves).";
    return false;
  }
  std::vector<uint8_t> vb;
  DirEntry ve;
  if (!storage::read_all(storage::from_utf8(version), vb) || !gci_consistent(vb, ve) ||
      damaged(check_gci(vb, nullptr))) {
    error = "This backup is damaged and cannot be used.";
    return false;
  }
  // It must fit: the other saves of the card plus this one (a deleted save comes back as a new file).
  const fs::path path = dir / storage::from_utf8(file);
  int blocks = ve.length, files = 1;
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(dir, ec)) {
    std::error_code e2;
    const std::string name = storage::to_utf8(de.path().filename());
    if (!de.is_regular_file(e2) || !has_suffix(name, ".gci") || storage::lower(name) == storage::lower(file)) continue;
    std::vector<uint8_t> other;
    DirEntry oe;
    if (!storage::read_all(de.path(), other) || !gci_consistent(other, oe)) continue;
    if (same_file(oe, ve)) {
      error = "The memory card has another file with the same name (" + name + ").";
      return false;
    }
    blocks += oe.length;
    files++;
  }
  if (blocks > card_capacity(dir) || files > CARD_MAX_FILE) {
    error = "There is not enough room for it on " + card_label(slot_of(c), card_dir) + " (it needs " +
            std::to_string(ve.length) + " blocks). Delete something on the card in the game first.";
    return false;
  }
  // The file there now is kept first: as the newest backup, or a damaged one as *.bad.
  std::vector<uint8_t> current;
  if (fs::exists(path, ec) && storage::read_all(path, current)) {
    if (current == vb) return true;
    if (!damaged(check_gci(current, nullptr))) {
      backup::keep(backup_store(c), file, current.data(), current.size(), kGciHeaderSize, true);
    } else if (kept_copy(path, current).empty() &&
               !storage::write_atomic(bad_name(path), current.data(), current.size())) {
      error = "The file that is there now could not be kept aside, so nothing was changed.";
      return false;
    }
  }
  if (!storage::write_atomic(path, vb.data(), vb.size())) {
    error = "The backup could not be written to the memory card folder.";
    return false;
  }
  storage::wait_pending();
  note_recovery(c, "restored " + file + " from its backup " +
                       storage::to_utf8(fs::path(storage::from_utf8(version)).filename()) + " (chosen by the player)");
  return true;
}

// ---- importing saves of a GameCube or Dolphin ----------------------------------------------------------------------

namespace {

// The refusal while the game has the card in folder `dir` mounted (the import runs in a program of its own).
bool mounted_now(const Card& c, const std::string& card_dir, std::string& error) {
  if (!c.attached) return false;
  error = "The game is using " + card_label(slot_of(c), card_dir) + " right now. Close the game, then import again.";
  return true;
}

}  // namespace

bool card_serial(const std::string& card_dir, uint64_t& serial, std::string& error, bool create) {
  if (!g_initialized) load_slots();  // memcard.ini: the size of new cards, the number of backups
  storage::wait_pending();
  serial = 0;
  const fs::path dir = storage::from_utf8(card_dir);
  Card standin;
  const Card& c = card_of(dir, standin);
  if (mounted_now(c, card_dir, error)) return false;
  Card info;  // card.ini as a mount reads it (no saves: the next mount lists them, as for a folder of copied files)
  info.dir = dir;
  std::vector<std::pair<int, std::string>> listed;
  const bool existed = read_info(info, listed);
  if (info.serial) {  // kept also when the rest of card.ini is incomplete: the game's check repairs it with this serial
    serial = info.serial;
    return true;
  }
  if (!create) return true;
  if (existed) {  // a card.ini without a serial number: nothing is lost
    std::vector<uint8_t> old;
    if (storage::read_all(dir / kCardInfoFile, old) &&
        !storage::write_atomic(bad_name(dir / kCardInfoFile), old.data(), old.size())) {
      error = "The memory card's settings (card.ini) could not be kept aside, so nothing was changed.";
      return false;
    }
  }
  info.serial = new_serial(slot_of(c));
  info.info_valid = true;
  info.info_text.clear();  // (write_info keeps an intact earlier text as a backup: this one has no serial number)
  if (!write_info(info)) {
    error = "The memory card folder could not be written:\n" + storage::to_utf8(dir.lexically_normal().make_preferred());
    return false;
  }
  storage::wait_pending();
  log("card: %s: %s\n", storage::to_utf8(dir.filename()).c_str(),
      existed ? "card.ini had no serial number: it got a new one for an import"
              : "a new card for an import (card.ini with a new serial number)");
  serial = info.serial;
  return true;
}

std::string card_file_like(const std::string& card_dir, const std::vector<uint8_t>& gci, std::vector<uint8_t>& bytes) {
  bytes.clear();
  DirEntry want;
  if (!gci_consistent(gci, want)) return "";
  const fs::path dir = storage::from_utf8(card_dir);
  std::vector<std::string> names;
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(dir, ec)) {
    std::error_code e2;
    const std::string name = storage::to_utf8(de.path().filename());
    if (de.is_regular_file(e2) && has_suffix(name, ".gci")) names.push_back(name);
  }
  std::sort(names.begin(), names.end());  // (as a mount: the first of two files with one name is the card's)
  for (const std::string& name : names) {
    std::vector<uint8_t> b;
    DirEntry e;
    if (storage::read_all(dir / storage::from_utf8(name), b) && gci_consistent(b, e) && same_file(e, want)) {
      bytes = std::move(b);
      return name;
    }
  }
  return "";
}

bool import_file(const std::string& card_dir, const std::vector<uint8_t>& gci, ImportOutcome& outcome,
                 std::string& host, std::string& error) {
  if (!g_initialized) load_slots();
  storage::wait_pending();
  host.clear();
  const fs::path dir = storage::from_utf8(card_dir);
  Card standin;
  const Card& c = card_of(dir, standin);
  if (mounted_now(c, card_dir, error)) return false;
  DirEntry ve;
  if (!gci_consistent(gci, ve)) {
    error = "This is not a consistent GameCube save file.";
    return false;
  }
  std::vector<uint8_t> current;
  std::string target = card_file_like(card_dir, gci, current);
  // It must fit: the other saves of the card plus this one.
  int blocks = ve.length, files = 1;
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(dir, ec)) {
    std::error_code e2;
    const std::string name = storage::to_utf8(de.path().filename());
    if (!de.is_regular_file(e2) || !has_suffix(name, ".gci") || storage::lower(name) == storage::lower(target))
      continue;
    std::vector<uint8_t> other;
    DirEntry oe;
    if (!storage::read_all(de.path(), other) || !gci_consistent(other, oe)) continue;
    blocks += oe.length;
    files++;
  }
  if (blocks > card_capacity(dir) || files > CARD_MAX_FILE) {
    error = "There is not enough room for it on " + card_label(slot_of(c), card_dir) + " (it needs " +
            std::to_string(ve.length) + " blocks). Delete something on the card in the game first.";
    return false;
  }
  if (target.empty()) {
    Card names;  // a free host name (no file of the folder has it)
    names.dir = dir;
    target = unique_host(names, ve, -1);
  }
  const fs::path path = dir / storage::from_utf8(target);
  host = target;
  if (!target.empty() && !current.empty()) {
    if (same_data(current, gci, kGciHeaderSize)) {
      outcome = ImportOutcome::kSame;
      return true;
    }
    // The file there now is kept first: as the newest backup, or a damaged one as *.bad.
    if (!damaged(check_gci(current, nullptr))) {
      backup::keep(backup_store(c), target, current.data(), current.size(), kGciHeaderSize, true);
    } else if (kept_copy(path, current).empty() &&
               !storage::write_atomic(bad_name(path), current.data(), current.size())) {
      error = "The file that is there now could not be kept aside, so nothing was changed.";
      return false;
    }
    outcome = ImportOutcome::kReplaced;
  } else {
    outcome = ImportOutcome::kAdded;
  }
  fs::create_directories(dir, ec);
  if (!storage::write_atomic(path, gci.data(), gci.size())) {
    error = "The save could not be written to the memory card folder.";
    return false;
  }
  storage::wait_pending();
  note_recovery(c, "imported " + target + " (a GameCube / Dolphin save, chosen by the player)");
  return true;
}

}  // namespace fzgx::port::card

using namespace fzgx::port;
using namespace fzgx::port::card;

extern "C" {

// ---- library -------------------------------------------------------------------------------------

void CARDInit(void) {
  if (g_initialized) return;
  g_initialized = true;
  g_encode = CARD_ENCODE_ANSI;  // OSGetFontEncode() of the US console
  const DVDDiskID boot = *DVDGetCurrentDiskID();
  load_slots();
  for (Card& c : g_card) {
    c.attached = false;
    c.result = CARD_RESULT_NOCARD;
    c.state = CARD_RESULT_NOCARD;
    c.disk_id = boot;
  }
}

s32 CARDGetResultCode(s32 chan) {
  safe_point();
  if (!valid_chan(chan)) return CARD_RESULT_FATAL_ERROR;
  return g_card[chan].result;
}

s32 CARDFreeBlocks(s32 chan, s32* bytesNotUsed, s32* filesNotUsed) {
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  const int free_blocks = std::max(0, user_blocks(c->size_mbit) - used_blocks(*c));
  int free_files = 0;
  for (const File& f : c->files)
    if (!f.used) free_files++;
  if (bytesNotUsed) *bytesNotUsed = free_blocks * kSector;
  if (filesNotUsed) *filesNotUsed = free_files;
  return put(*c, CARD_RESULT_READY);
}

s32 CARDGetXferredBytes(s32 chan) { return valid_chan(chan) ? g_card[chan].xferred : 0; }

s32 CARDGetSerialNo(s32 chan, u64* serialNo) {
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (serialNo) *serialNo = c->serial;
  return put(*c, CARD_RESULT_READY);
}

u16 __CARDGetFontEncode(void) { return g_encode; }

u16 __CARDSetFontEncode(u16 encode) {
  const u16 old = g_encode;
  if (encode <= CARD_ENCODE_SJIS) g_encode = encode;
  return old;
}

const DVDDiskID* CARDGetDiskID(s32 chan) { return valid_chan(chan) ? &g_card[chan].disk_id : nullptr; }

s32 CARDSetDiskID(s32 chan, const DVDDiskID* diskID) {
  if (!valid_chan(chan)) return CARD_RESULT_FATAL_ERROR;
  Card& c = g_card[chan];
  if (c.result == CARD_RESULT_BUSY) return CARD_RESULT_BUSY;
  c.disk_id = diskID ? *diskID : *DVDGetCurrentDiskID();
  return CARD_RESULT_READY;
}

// ---- card ------------------------------------------------------------------------------------------

s32 CARDProbeEx(s32 chan, s32* memSize, s32* sectorSize) {
  safe_point();
  if (!valid_chan(chan)) return CARD_RESULT_FATAL_ERROR;
  Card& c = g_card[chan];
  if (!c.inserted) return CARD_RESULT_NOCARD;
  if (c.probe_mbit == 0) c.probe_mbit = c.attached && c.info_valid ? c.size_mbit : peek_size(c);
  if (memSize) *memSize = c.probe_mbit;
  if (sectorSize) *sectorSize = kSector;
  return CARD_RESULT_READY;
}

s32 CARDMountAsync(s32 chan, void*, CARDCallback detachCallback, CARDCallback attachCallback) {
  return note_async("mount", chan, "", 0, attachCallback,
                    [&](CARDCallback cb) { return mount(chan, detachCallback, cb, true); });
}

s32 CARDMount(s32 chan, void*, CARDCallback detachCallback) {
  safe_point();
  return note("mount", chan, "", 0, mount(chan, detachCallback, nullptr, false));
}

s32 CARDUnmount(s32 chan) {
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return note("unmount", chan, "", 0, r);
  do_unmount(*c, CARD_RESULT_NOCARD);
  return note("unmount", chan, "", 0, CARD_RESULT_READY);
}

s32 CARDCheckExAsync(s32 chan, s32* xferBytes, CARDCallback callback) {
  return note_async("check", chan, "", 0, callback, [&](CARDCallback cb) { return check(chan, xferBytes, cb, true); });
}
s32 CARDCheckAsync(s32 chan, CARDCallback callback) {
  return note_async("check", chan, "", 0, callback, [&](CARDCallback cb) { return check(chan, nullptr, cb, true); });
}
s32 CARDCheckEx(s32 chan, s32* xferBytes) {
  safe_point();
  return note("check", chan, "", 0, check(chan, xferBytes, nullptr, false));
}
s32 CARDCheck(s32 chan) {
  safe_point();
  return note("check", chan, "", 0, check(chan, nullptr, nullptr, false));
}

s32 CARDFormatAsync(s32 chan, CARDCallback callback) {
  return note_async("format", chan, "", 0, callback, [&](CARDCallback cb) { return format(chan, cb, true); });
}
s32 CARDFormat(s32 chan) {
  safe_point();
  return note("format", chan, "", 0, format(chan, nullptr, false));
}

// ---- files -----------------------------------------------------------------------------------------

static s32 open_named(s32 chan, const char* fileName, CARDFileInfo* fileInfo) {
  if (!fileInfo || !fileName) return CARD_RESULT_FATAL_ERROR;
  fileInfo->chan = -1;
  Card* c = nullptr;
  const s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  const int no = find_file(*c, fileName);
  if (no < 0) return put(*c, CARD_RESULT_NOFILE);
  fileInfo->chan = chan;
  fileInfo->fileNo = no;
  fileInfo->offset = 0;
  fileInfo->length = 0;
  fileInfo->iBlock = c->files[no].ent.startBlock;
  return put(*c, CARD_RESULT_READY);
}

s32 CARDOpen(s32 chan, const char* fileName, CARDFileInfo* fileInfo) {
  return note("open", chan, fileName ? fileName : "?", 0, open_named(chan, fileName, fileInfo));
}

static s32 open_number(s32 chan, s32 fileNo, CARDFileInfo* fileInfo) {
  if (!fileInfo || fileNo < 0 || fileNo >= CARD_MAX_FILE) return CARD_RESULT_FATAL_ERROR;
  fileInfo->chan = -1;
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  r = readable(*c, c->files[fileNo]);
  if (r < 0) return put(*c, r);
  fileInfo->chan = chan;
  fileInfo->fileNo = fileNo;
  fileInfo->offset = 0;
  fileInfo->length = 0;
  fileInfo->iBlock = c->files[fileNo].ent.startBlock;
  return put(*c, CARD_RESULT_READY);
}

s32 CARDFastOpen(s32 chan, s32 fileNo, CARDFileInfo* fileInfo) {
  const s32 r = open_number(chan, fileNo, fileInfo);
  return note("open", chan, file_label(chan, fileNo), 0, r);
}

s32 CARDClose(CARDFileInfo* fileInfo) {
  if (!fileInfo) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  const s32 r = get_block(fileInfo->chan, c);
  if (r < 0) return r;
  fileInfo->chan = -1;
  return put(*c, CARD_RESULT_READY);
}

s32 CARDCreateAsync(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo, CARDCallback callback) {
  return note_async("create", chan, fileName ? fileName : "?", static_cast<s32>(size), callback,
                    [&](CARDCallback cb) { return create(chan, fileName, size, fileInfo, cb, true); });
}
s32 CARDCreate(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo) {
  safe_point();
  return note("create", chan, fileName ? fileName : "?", static_cast<s32>(size),
              create(chan, fileName, size, fileInfo, nullptr, false));
}

s32 CARDReadAsync(CARDFileInfo* fileInfo, void* addr, s32 length, s32 offset, CARDCallback callback) {
  const s32 chan = fileInfo ? fileInfo->chan : -1;
  return note_async("read", chan, file_label(chan, fileInfo ? fileInfo->fileNo : -1), length, callback,
                    [&](CARDCallback cb) { return read(fileInfo, addr, length, offset, cb, true); });
}
s32 CARDRead(CARDFileInfo* fileInfo, void* addr, s32 length, s32 offset) {
  safe_point();
  const s32 chan = fileInfo ? fileInfo->chan : -1;
  const std::string file = file_label(chan, fileInfo ? fileInfo->fileNo : -1);
  return note("read", chan, file, length, read(fileInfo, addr, length, offset, nullptr, false));
}

s32 CARDWriteAsync(CARDFileInfo* fileInfo, const void* addr, s32 length, s32 offset, CARDCallback callback) {
  const s32 chan = fileInfo ? fileInfo->chan : -1;
  return note_async("write", chan, file_label(chan, fileInfo ? fileInfo->fileNo : -1), length, callback,
                    [&](CARDCallback cb) { return write(fileInfo, addr, length, offset, cb, true); });
}
s32 CARDWrite(CARDFileInfo* fileInfo, const void* addr, s32 length, s32 offset) {
  safe_point();
  const s32 chan = fileInfo ? fileInfo->chan : -1;
  const std::string file = file_label(chan, fileInfo ? fileInfo->fileNo : -1);
  return note("write", chan, file, length, write(fileInfo, addr, length, offset, nullptr, false));
}

s32 CARDFastDeleteAsync(s32 chan, s32 fileNo, CARDCallback callback) {
  return note_async("delete", chan, file_label(chan, fileNo), 0, callback,
                    [&](CARDCallback cb) { return fast_delete(chan, fileNo, cb, true); });
}
s32 CARDFastDelete(s32 chan, s32 fileNo) {
  safe_point();
  const std::string file = file_label(chan, fileNo);
  return note("delete", chan, file, 0, fast_delete(chan, fileNo, nullptr, false));
}

s32 CARDDeleteAsync(s32 chan, const char* fileName, CARDCallback callback) {
  return note_async("delete", chan, fileName ? fileName : "?", 0, callback,
                    [&](CARDCallback cb) { return delete_named(chan, fileName, cb, true); });
}
s32 CARDDelete(s32 chan, const char* fileName) {
  safe_point();
  return note("delete", chan, fileName ? fileName : "?", 0, delete_named(chan, fileName, nullptr, false));
}

s32 CARDRenameAsync(s32 chan, const char* oldName, const char* newName, CARDCallback callback) {
  const std::string file = std::string(oldName ? oldName : "?") + " -> " + (newName ? newName : "?");
  return note_async("rename", chan, file, 0, callback, [&](CARDCallback cb) {
    return fzgx::port::card::rename(chan, oldName, newName, cb, true);
  });
}
s32 CARDRename(s32 chan, const char* oldName, const char* newName) {
  safe_point();
  const std::string file = std::string(oldName ? oldName : "?") + " -> " + (newName ? newName : "?");
  return note("rename", chan, file, 0, fzgx::port::card::rename(chan, oldName, newName, nullptr, false));
}

s32 CARDGetStatus(s32 chan, s32 fileNo, CARDStat* stat) {
  if (fileNo < 0 || fileNo >= CARD_MAX_FILE || !stat) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  const s32 r0 = get_block(chan, c);
  if (r0 < 0) return r0;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  const File& f = c->files[fileNo];
  const s32 r = readable(*c, f);
  if (r >= 0) {
    std::memcpy(stat->fileName, f.ent.fileName, CARD_FILENAME_MAX);
    stat->length = u32(f.ent.length) * kSector;
    stat->time = f.ent.time;
    std::memcpy(stat->gameName, f.ent.gameName, 4);
    std::memcpy(stat->company, f.ent.company, 2);
    stat->bannerFormat = f.ent.bannerFormat;
    stat->iconAddr = f.ent.iconAddr;
    stat->iconFormat = f.ent.iconFormat;
    stat->iconSpeed = f.ent.iconSpeed;
    stat->commentAddr = f.ent.commentAddr;
    DirEntry e = f.ent;
    compute_icon_offsets(e, stat);
  }
  return put(*c, r);
}

s32 CARDSetStatusAsync(s32 chan, s32 fileNo, CARDStat* stat, CARDCallback callback) {
  return set_status(chan, fileNo, stat, callback, true);
}
s32 CARDSetStatus(s32 chan, s32 fileNo, CARDStat* stat) {
  safe_point();
  return set_status(chan, fileNo, stat, nullptr, false);
}

s32 CARDGetAttributes(s32 chan, s32 fileNo, u8* attr) {
  if (fileNo < 0 || fileNo >= CARD_MAX_FILE) return CARD_RESULT_FATAL_ERROR;
  Card* c = nullptr;
  s32 r = get_block(chan, c);
  if (r < 0) return r;
  if (c->state != CARD_RESULT_READY) return put(*c, CARD_RESULT_BROKEN);
  r = readable(*c, c->files[fileNo]);
  if (r >= 0 && attr) *attr = c->files[fileNo].ent.permission;
  return put(*c, r);
}

s32 CARDSetAttributesAsync(s32 chan, s32 fileNo, u8 attr, CARDCallback callback) {
  return set_attributes(chan, fileNo, attr, callback, true);
}
s32 CARDSetAttributes(s32 chan, s32 fileNo, u8 attr) {
  safe_point();
  return set_attributes(chan, fileNo, attr, nullptr, false);
}

}  // extern "C"
