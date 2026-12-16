// The save import (src/app/save_import.h, save_import_walk.h, card::card_serial / import_file; docs/INPUT_AND_SAVES.md
// "Importing GameCube / Dolphin saves"): console files made by the test's own writer (save_import_console.h) for every
// kind are converted into exactly the port's files; spot checks of the game data's console bytes; the destination
// card's serial number and the stick calibration rule; a checksum that reads the same in both byte orders; refusals;
// files of the wrong length for their kind; seeded mutations (the checksum recomputed after each) with the input and
// output placed right before a page that cannot be read or written; the game's check of a console file (2), a converted
// one (1) and a damaged one (0); the walk's placement on a card folder, its questions and its exit codes. No game data
// needed (the disc's game code comes from a made-up sys/boot.bin).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "card/card_internal.h"
#include "card/notice.h"
#include "card/storage.h"
#include "dolphin/card.h"
#include "dolphin/dvd.h"
#include "port.h"
#include "save_import.h"
#include "save_import_console.h"
#include "save_import_walk.h"

extern "C" int save_check_game_file(const uint8_t game_name[4], const uint8_t company[2], const char* file_name,
                                    const uint8_t* data, size_t size);
extern "C" u16 crc16_calc(const void* data, s32 size);

namespace fs = std::filesystem;
namespace card = fzgx::port::card;
namespace storage = fzgx::port::storage;
using namespace save_import_test;
using Bytes = std::vector<uint8_t>;

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

// ---- helpers ------------------------------------------------------------------------------------------------------

static const uint64_t kSerial = 0x0F1E2D3C4B5A6978ull;  // the destination card's serial number in the tests

static Bytes read_file(const fs::path& p) {
  Bytes b;
  storage::read_all(p, b);
  return b;
}
static void write_file(const fs::path& p, const Bytes& b) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  storage::write_atomic(p, b.data(), b.size());
  storage::wait_pending();
}
static void write_text(const fs::path& p, const std::string& text) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  storage::write_atomic(p, text);
  storage::wait_pending();
}
// The checksum a file of the port stores: crc16_calc over the data from byte 2.
static uint16_t crc16_check_value(const Bytes& gci) {
  return crc16_calc(gci.data() + kEntry + 2, static_cast<s32>(gci.size() - kEntry - 2));
}
static uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (p[2] << 8) | p[3]; }
static uint64_t be64(const uint8_t* p) { return (uint64_t(be32(p)) << 32) | be32(p + 4); }
template <typename T>
static T host(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}
template <typename T>
static void put_host(uint8_t* p, T v) {
  std::memcpy(p, &v, sizeof v);
}

static int check_game_file(const Bytes& gci) {
  if (gci.size() < kEntry) return -9;  // no file
  return save_check_game_file(gci.data(), gci.data() + 4, reinterpret_cast<const char*>(gci.data() + 8),
                              gci.data() + kEntry, gci.size() - kEntry);
}

static const int8_t kGateNew[8][2] = {{75, 0}, {53, 53}, {0, 75}, {-53, 53}, {-75, 0}, {-53, -53}, {0, -75}, {53, -53}};

// The game data's serial number parts and stick calibration in a plain payload: what the conversion writes.
static void set_serial(Bytes& plain, uint64_t serial) {
  put_host<uint16_t>(&plain[0x01A0], static_cast<uint16_t>(serial));
  put_host<uint16_t>(&plain[0x5520], static_cast<uint16_t>(serial >> 16));
  put_host<uint16_t>(&plain[0x0000], static_cast<uint16_t>(serial >> 32));
  put_host<uint16_t>(&plain[0x0006], static_cast<uint16_t>(serial >> 48));
}
static void set_gate_new(Bytes& plain) {
  for (int p = 0; p < 4; p++) {
    std::memcpy(&plain[0x0008 + p * 16], kGateNew, 16);
    plain[0x0048 + p * 2] = 8;
    plain[0x0048 + p * 2 + 1] = 8;
  }
}

// A console file of a kind made from a plain payload.
static Bytes console_gci(int kind, const Bytes& plain, const std::string& name, const char* game = "GFZE",
                         int checksum_bytes = 0) {
  return gci_file(kind, game, name, version_of(kind), console_payload(kind, plain), true, checksum_bytes);
}
// What the conversion of `console` must give: its bytes with the port's payload and the checksum in host order.
static Bytes expected_native(int kind, const Bytes& console, const Bytes& plain) {
  Bytes e = console;
  const Bytes n = native_payload(kind, plain);
  std::memcpy(&e[kEntry + kHeader], n.data(), n.size());
  set_checksum(e, false);
  return e;
}
static Bytes convert(const Bytes& in, int* verdict = nullptr, uint64_t serial = kSerial, const Bytes* replaced = nullptr) {
  Bytes out(in.size(), 0xEE);
  const int v = save_import_convert(in.data(), in.size(), serial, replaced ? replaced->data() : nullptr,
                                    replaced ? replaced->size() : 0, out.data());
  if (verdict) *verdict = v;
  return out;
}
static int identify(const Bytes& in) { return save_import_identify(in.data(), in.size(), nullptr); }

// The input and the output of a conversion right before a page that cannot be read or written (an over-read or
// over-write ends the test with an access violation).
struct Guarded {
  uint8_t* base = nullptr;
  size_t total = 0;
  uint8_t* place(size_t n) {
#ifdef _WIN32
    const size_t page = 4096;
    total = (n + page - 1) / page * page + page;
    base = static_cast<uint8_t*>(VirtualAlloc(nullptr, total, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD old;
    VirtualProtect(base + total - page, page, PAGE_NOACCESS, &old);
    return base + total - page - n;
#else
    total = n + 1;
    base = new uint8_t[total];
    return base;
#endif
  }
  ~Guarded() {
#ifdef _WIN32
    if (base) VirtualFree(base, 0, MEM_RELEASE);
#else
    delete[] base;
#endif
  }
};
static int convert_guarded(const Bytes& in) {
  Guarded gin, gout;
  uint8_t* p = gin.place(in.size());
  if (!in.empty()) std::memcpy(p, in.data(), in.size());
  uint8_t* o = gout.place(in.size());
  SaveImportInfo info;
  const int v = save_import_identify(p, in.size(), &info);
  const int c = save_import_convert(p, in.size(), kSerial, nullptr, 0, o);
  return v == c ? v : -100;
}

// Notices answered from a script (as test_card.cpp): each answer is the start of a button label ("" = cancel).
struct ScriptUi : card::notice::Ui {
  std::vector<std::string> answers;
  size_t next = 0;
  std::vector<std::string> texts, titles;
  int ask(Kind, const std::string& title, const std::string& text, const std::vector<std::string>& b, int,
          int cancel_button) override {
    titles.push_back(title);
    texts.push_back(text);
    if (next >= answers.size()) return cancel_button;
    const std::string a = answers[next++];
    for (size_t i = 0; i < b.size() && !a.empty(); i++)
      if (b[i].rfind(a, 0) == 0) return static_cast<int>(i);
    return cancel_button;
  }
  void open_folder(const std::string&) override {}
  void reset(std::vector<std::string> a) {
    *this = ScriptUi{};
    answers = std::move(a);
  }
  bool said(const std::string& part) const {
    for (const std::string& t : texts)
      if (t.find(part) != std::string::npos) return true;
    return false;
  }
};

// Every file under a folder with its bytes (to tell that nothing was written).
static std::map<std::string, Bytes> snapshot(const fs::path& dir) {
  std::map<std::string, Bytes> m;
  std::error_code ec;
  for (const fs::directory_entry& de : fs::recursive_directory_iterator(dir, ec))
    if (de.is_regular_file()) m[storage::to_utf8(de.path().lexically_relative(dir))] = read_file(de.path());
  return m;
}

static void set_slot_a(const fs::path& save, const std::string& folder) {
  card::SlotSettings s;
  s.slot[0] = folder;
  card::save_slot_settings(storage::to_utf8(save), s);
  storage::wait_pending();
}

static uint64_t card_ini_serial(const fs::path& card_dir) {
  std::vector<storage::IniEntry> ini;
  if (!storage::read_ini(card_dir / "card.ini", ini)) return 0;
  for (const storage::IniEntry& e : ini)
    if (e.section.empty() && e.key == "serial") return std::strtoull(e.value.c_str(), nullptr, 16);
  return 0;
}

// A small save of another kind of the game for filling cards (1 block: an entry and 8 KB).
static Bytes filler(int n, int blocks) {
  Bytes f(kEntry + size_t(blocks) * kBlock, 0);
  card::DirEntry e;
  std::memcpy(e.gameName, "GFZE", 4);
  std::memcpy(e.company, "8P", 2);
  const std::string name = "filler" + std::to_string(n);
  std::memcpy(e.fileName, name.data(), name.size());
  e.length = static_cast<u16>(blocks);
  card::encode_header(e, f.data());
  return f;
}

// ---- the cases ----------------------------------------------------------------------------------------------------

// 1 + 4. Every kind: converted into exactly the port's file; the game's check: 2 for the console file, 1 converted.
static void test_every_kind() {
  for (int kind = kGame; kind <= kReplay; kind++) {
    const size_t size = payload_size(kind);
    Bytes plain = make_plain(kind, 11, size);
    if (kind == kGame) {
      set_serial(plain, kSerial);
      set_gate_new(plain);
    }
    const Bytes in = console_gci(kind, plain, file_name(kind, 1, size));
    int verdict = -1;
    const Bytes out = convert(in, &verdict);
    CHECK(verdict == SAVE_IMPORT_OK);
    const Bytes want = expected_native(kind, in, plain);
    CHECK(out == want);
    if (out != want) {
      for (size_t i = 0; i < out.size(); i++)
        if (out[i] != want[i]) {
          std::fprintf(stderr, "kind %d: first difference at file byte 0x%zX (payload 0x%zX)\n", kind, i,
                       i - kEntry - kHeader);
          break;
        }
    }
    CHECK(host<uint16_t>(&out[kEntry]) == crc16_check_value(out));
    CHECK(check_game_file(in) == 2);
    CHECK(check_game_file(out) == 1);
    CHECK(identify(out) == SAVE_IMPORT_ALREADY_NATIVE);
    // a damaged one (one payload byte changed): 0
    Bytes bad = out;
    bad[kEntry + kHeader + 5] ^= 0x40;
    CHECK(check_game_file(bad) == 0);
    // the plain payload back from the port's file
    CHECK(plain_of_native(kind, payload_of(out, size)) == plain);
  }
}

// 2. The game data's console bytes, checked from the console offsets; the converted values through the port's
// structures (the test's own values).
static void test_game_spots() {
  Bytes plain = make_plain(kGame, 23, payload_size(kGame));
  uint8_t* pr = &plain[kProgress];
  put_host<uint64_t>(pr + 0x00, 0x0000012345ABCDEFull);  // pilots unlocked
  put_host<uint32_t>(pr + 0x60, 0x2468ACE1u);            // the key
  put_host<uint32_t>(pr + 0x48F8, 54321u);               // tickets
  put_host<uint16_t>(pr + 0x4B5C + 0xA + 80, 0xBEEF);    // interview_flags[40]
  put_host<uint32_t>(pr + 0xF8 + 5 * 0x180 + 3 * 0x20, 0x01020304u);  // records[5], entry 3: time
  put_host<uint16_t>(pr + 0xF8 + 5 * 0x180 + 3 * 0x20 + 0x18, 0x0A0B);  // ... its maximum speed
  put_host<uint16_t>(pr + 0x64 + 0x30 * 2 + 0x0A + 4 * 9, 0x0123);     // story[2].best_times[9].msec
  put_host<uint32_t>(&plain[0x55C2], 0x12345678u);       // the save time: one u32
  set_serial(plain, 0x1111222233334444ull);
  const Bytes in = console_gci(kGame, plain, "f_zero.dat");
  // the console's bytes: the progress decrypted with its big-endian key
  Bytes cp(in.begin() + kEntry + kHeader + kProgress, in.begin() + kEntry + kHeader + kProgress + 0x5360);
  CHECK(be32(&cp[0x60]) == 0x2468ACE1u);
  progress_crypt(cp.data(), be32(&cp[0x60]));
  CHECK(be64(&cp[0x00]) == 0x0000012345ABCDEFull);
  CHECK(cp[0x48F8] == 0x00 && cp[0x48F9] == 0x00 && cp[0x48FA] == 0xD4 && cp[0x48FB] == 0x31);
  CHECK(be16(&cp[0x4B5C + 0xA + 80]) == 0xBEEF);
  CHECK(be32(&cp[0xF8 + 5 * 0x180 + 3 * 0x20]) == 0x01020304u);
  CHECK(be16(&cp[0xF8 + 5 * 0x180 + 3 * 0x20 + 0x18]) == 0x0A0B);
  CHECK(be16(&cp[0x64 + 0x30 * 2 + 0x0A + 4 * 9]) == 0x0123);
  const uint8_t* cd = &in[kEntry + kHeader];
  CHECK(cd[0x55C2] == 0x12 && cd[0x55C3] == 0x34 && cd[0x55C4] == 0x56 && cd[0x55C5] == 0x78);
  CHECK(be16(&cd[0x01A0]) == 0x4444 && be16(&cd[0x5520]) == 0x3333 && be16(&cd[0x0000]) == 0x2222 &&
        be16(&cd[0x0006]) == 0x1111);
  // converted (to the test card's serial number): the values in the host's order, the progress encrypted again
  int verdict = -1;
  const Bytes out = convert(in, &verdict);
  CHECK(verdict == SAVE_IMPORT_OK);
  const uint8_t* nd = &out[kEntry + kHeader];
  Bytes np(nd + kProgress, nd + kProgress + 0x5360);
  CHECK(host<uint32_t>(&np[0x60]) == 0x2468ACE1u);
  progress_crypt(np.data(), host<uint32_t>(&np[0x60]));
  CHECK(host<uint64_t>(&np[0x00]) == 0x0000012345ABCDEFull);
  CHECK(host<uint32_t>(&np[0x48F8]) == 54321u);
  CHECK(host<uint16_t>(&np[0x4B5C + 0xA + 80]) == 0xBEEF);
  CHECK(host<uint32_t>(&np[0xF8 + 5 * 0x180 + 3 * 0x20]) == 0x01020304u);
  CHECK(host<uint16_t>(&np[0xF8 + 5 * 0x180 + 3 * 0x20 + 0x18]) == 0x0A0B);
  CHECK(host<uint32_t>(&nd[0x55C2]) == 0x12345678u);
  CHECK(save_import_game_serial(out.data(), out.size()) == kSerial);
  // the same input gives the same bytes
  CHECK(convert(in) == out);
  CHECK(unlocks_line(np.data()).find("tickets 54321") != std::string::npos);
}

// 3. The serial number; the stick calibration from the game data the import replaces, else a new game data's.
static void test_serial_and_gate() {
  const Bytes plain = make_plain(kGame, 31, payload_size(kGame));  // the console's own calibration: other bytes
  const Bytes in = console_gci(kGame, plain, "f_zero.dat");
  const Bytes out = convert(in);
  CHECK(save_import_game_serial(out.data(), out.size()) == kSerial);
  const uint8_t* nd = &out[kEntry + kHeader];
  for (int p = 0; p < 4; p++) {
    CHECK(std::memcmp(nd + 0x0008 + p * 16, kGateNew, 16) == 0);
    CHECK(nd[0x0048 + p * 2] == 8 && nd[0x0049 + p * 2] == 8);
  }
  // a port's game data with its own calibration: kept
  Bytes mine = make_plain(kGame, 32, payload_size(kGame));
  for (int i = 0; i < 0x40; i++) mine[0x0008 + i] = static_cast<uint8_t>(0x30 + i);
  for (int i = 0; i < 8; i++) mine[0x0048 + i] = static_cast<uint8_t>(3 + i);
  const Bytes replaced = gci_file(kGame, "GFZE", "f_zero.dat", 0x0B, native_payload(kGame, mine), false);
  const Bytes out2 = convert(in, nullptr, kSerial, &replaced);
  CHECK(std::memcmp(&out2[kEntry + kHeader + 0x0008], &mine[0x0008], 0x48) == 0);
  // everything else of the console's file comes with it
  Bytes expect = plain;
  set_serial(expect, kSerial);
  std::memcpy(&expect[0x0008], &mine[0x0008], 0x48);
  CHECK(out2 == expected_native(kGame, in, expect));
  // a damaged one is not used: the new game data's values
  Bytes broken = replaced;
  broken[kEntry + kHeader + 0x100] ^= 1;
  const Bytes out3 = convert(in, nullptr, kSerial, &broken);
  CHECK(std::memcmp(&out3[kEntry + kHeader + 0x0008], kGateNew, 16) == 0);
}

// A checksum whose two bytes are equal reads the same in both orders.
static void test_palindromes() {
  // emblems and replays: the same bytes in both formats -> console files
  for (int kind : {kEmblem, kReplay}) {
    const size_t size = payload_size(kind);
    const Bytes plain = make_plain(kind, 41, size);
    const Bytes in = console_gci(kind, plain, file_name(kind, 2, size), "GFZE", 1);
    CHECK(in[kEntry] == in[kEntry + 1]);
    int verdict = -1;
    const Bytes out = convert(in, &verdict);
    CHECK(verdict == SAVE_IMPORT_OK);
    CHECK(out == in);  // (the checksum's two bytes are equal: the same in host order)
  }
  // game data: the progress as a game makes it, read in the console's order
  Bytes game = make_plain(kGame, 42, payload_size(kGame));
  uint8_t* pr = &game[kProgress];
  put_host<uint64_t>(pr + 0x00, 0x1FFull);
  for (int d = 0; d < 3; d++) {
    put_host<uint16_t>(pr + 0x64 + 0x30 * d, 0xFFC0);
    put_host<uint16_t>(pr + 0x64 + 0x30 * d + 2, 0x7FC0);
  }
  put_host<uint32_t>(pr + 0x48F8, 4321u);
  set_serial(game, kSerial);
  set_gate_new(game);
  const Bytes gin = console_gci(kGame, game, "f_zero.dat", "GFZE", 1);
  CHECK(gin[kEntry] == gin[kEntry + 1]);
  int verdict = -1;
  Bytes out = convert(gin, &verdict);
  CHECK(verdict == SAVE_IMPORT_OK);
  CHECK(out == expected_native(kGame, gin, game));
  // ... and the same game data in the port's order: already a Project Zero file
  Bytes native_pal = gci_file(kGame, "GFZE", "f_zero.dat", 0x0B, native_payload(kGame, game), false, 1);
  CHECK(identify(native_pal) == SAVE_IMPORT_ALREADY_NATIVE);
  // ghost: 600 frames read big-endian
  Bytes ghost = make_plain(kGhost, 43, payload_size(kGhost));
  put_host<uint16_t>(&ghost[0x18], 600);
  const Bytes hin = console_gci(kGhost, ghost, file_name(kGhost, 3, 0), "GFZE", 1);
  out = convert(hin, &verdict);
  CHECK(verdict == SAVE_IMPORT_OK);
  CHECK(out == expected_native(kGhost, hin, ghost));
  const Bytes hnat = gci_file(kGhost, "GFZE", file_name(kGhost, 3, 0), 1, native_payload(kGhost, ghost), false, 1);
  CHECK(identify(hnat) == SAVE_IMPORT_ALREADY_NATIVE);
  // garage: the machines' flags (only the two top bits are used)
  Bytes garage = make_plain(kGarage, 44, payload_size(kGarage));
  for (int m = 0; m < 4; m++) put_host<uint32_t>(&garage[m * 0x81C0], m == 2 ? 0u : 0x80000000u);
  const Bytes gain = console_gci(kGarage, garage, "fzc.dat", "GFZE", 1);
  out = convert(gain, &verdict);
  CHECK(verdict == SAVE_IMPORT_OK);
  CHECK(out == expected_native(kGarage, gain, garage));
  // a garage without machines tells nothing: refused with its own reason
  for (int m = 0; m < 4; m++) put_host<uint32_t>(&garage[m * 0x81C0], 0u);
  const Bytes empty = console_gci(kGarage, garage, "fzc.dat", "GFZE", 1);
  CHECK(identify(empty) == SAVE_IMPORT_UNCLEAR_ORDER);
  // without equal checksum bytes the port's file is told by its checksum alone
  CHECK(identify(gci_file(kGarage, "GFZE", "fzc.dat", 1, native_payload(kGarage, garage), false, 0)) ==
        SAVE_IMPORT_ALREADY_NATIVE);
}

// The card layer's check (save_check.c through the hook src/app/save_notices.cpp installs; the same mapping here) of a
// file whose checksum's two bytes are equal (P-1000): a save of a GameCube or Dolphin copied straight into a card folder
// is told by the import's rule (its contents) and set aside as any other console file; the port's own files, emblems,
// replays and files whose contents cannot tell stay intact.
static card::SaveCheck card_check(const card::DirEntry& e, const uint8_t* data, size_t size) {
  const int r = save_check_game_file(e.gameName, e.company, e.fileName, data, size);
  return r == 2   ? card::SaveCheck::kConsoleFile
         : r > 0  ? card::SaveCheck::kValid
         : r == 0 ? card::SaveCheck::kDamaged
                  : card::SaveCheck::kUnknown;
}

static void test_card_palindromes(const fs::path& save) {
  // game data: the progress as a game makes it (as test_palindromes)
  Bytes game = make_plain(kGame, 42, payload_size(kGame));
  uint8_t* pr = &game[kProgress];
  put_host<uint64_t>(pr + 0x00, 0x1FFull);
  for (int d = 0; d < 3; d++) {
    put_host<uint16_t>(pr + 0x64 + 0x30 * d, 0xFFC0);
    put_host<uint16_t>(pr + 0x64 + 0x30 * d + 2, 0x7FC0);
  }
  put_host<uint32_t>(pr + 0x48F8, 4321u);
  set_serial(game, kSerial);
  set_gate_new(game);
  const Bytes gcon = console_gci(kGame, game, "f_zero.dat", "GFZE", 1);
  const Bytes gnat = gci_file(kGame, "GFZE", "f_zero.dat", 0x0B, native_payload(kGame, game), false, 1);
  CHECK(gcon[kEntry] == gcon[kEntry + 1] && gnat[kEntry] == gnat[kEntry + 1]);
  CHECK(check_game_file(gcon) == 2);  // P-1000: was 1 (taken for the port's file)
  CHECK(check_game_file(gnat) == 1);
  // ghost: 600 frames (read in the host's order: 22530)
  Bytes ghost = make_plain(kGhost, 43, payload_size(kGhost));
  put_host<uint16_t>(&ghost[0x18], 600);
  const std::string ghost_con_name = file_name(kGhost, 3, 0), ghost_nat_name = file_name(kGhost, 4, 0);
  const Bytes hcon = console_gci(kGhost, ghost, ghost_con_name, "GFZE", 1);
  const Bytes hnat = gci_file(kGhost, "GFZE", ghost_nat_name, 1, native_payload(kGhost, ghost), false, 1);
  CHECK(hcon[kEntry] == hcon[kEntry + 1] && hnat[kEntry] == hnat[kEntry + 1]);
  CHECK(check_game_file(hcon) == 2);  // P-1000: was 1
  CHECK(check_game_file(hnat) == 1);
  // garage: machines in slots 0, 1, 3
  Bytes garage = make_plain(kGarage, 44, payload_size(kGarage));
  for (int m = 0; m < 4; m++) put_host<uint32_t>(&garage[m * 0x81C0], m == 2 ? 0u : 0x80000000u);
  const Bytes acon = console_gci(kGarage, garage, "fzc.dat", "GFZE", 1);
  CHECK(check_game_file(acon) == 2);  // P-1000: was 1
  CHECK(check_game_file(gci_file(kGarage, "GFZE", "fzc.dat", 1, native_payload(kGarage, garage), false, 1)) == 1);
  // contents that cannot tell: read as the port's (a garage without machines; a ghost whose count is at most 1000 in
  // both orders: 0x0201 = 513 / 258)
  for (int m = 0; m < 4; m++) put_host<uint32_t>(&garage[m * 0x81C0], 0u);
  CHECK(check_game_file(console_gci(kGarage, garage, "fzc.dat", "GFZE", 1)) == 1);
  Bytes ghost_short = ghost;
  put_host<uint16_t>(&ghost_short[0x18], 0x0201);
  CHECK(check_game_file(console_gci(kGhost, ghost_short, file_name(kGhost, 5, 0), "GFZE", 1)) == 1);
  // emblems and replays: the same bytes in both formats, the game reads them right
  for (int kind : {kEmblem, kReplay}) {
    const size_t size = payload_size(kind);
    const Bytes e = console_gci(kind, make_plain(kind, 45, size), file_name(kind, 6, size), "GFZE", 1);
    CHECK(e[kEntry] == e[kEntry + 1]);
    CHECK(check_game_file(e) == 1);
  }

  // the rule never calls a ghost the game wrote a console file: every count the game writes (at most 999 frames,
  // ghost.c ghost_rec_pack_step) read in the host's order
  {
    Bytes data(kHeader + payload_size(kGhost), 0);
    data[2] = static_cast<uint8_t>(kGhost);
    int console = 0;
    for (uint32_t n = 1; n < 1000; n++) {
      put_host<uint16_t>(&data[kHeader + 0x18], static_cast<uint16_t>(n));
      console += save_import_equal_checksum_order("fzg0001.dat", data.data(), data.size()) == SAVE_IMPORT_ORDER_CONSOLE;
    }
    CHECK(console == 0);
    CHECK(save_import_equal_checksum_order("fzg0001.dat", data.data(), data.size() - 1) == SAVE_IMPORT_ORDER_UNCLEAR);
    CHECK(save_import_equal_checksum_order("fze0200.dat", data.data(), 4) == SAVE_IMPORT_ORDER_SAME);
  }

  // a mount: the console files are set aside as <name>.bad (no backup here), the port's file stays
  set_slot_a(save, "card_pal");
  const fs::path cp = save / "card_pal";
  const std::string g_host = "8P-GFZE-f_zero.dat.gci", h_host = "8P-GFZE-" + ghost_con_name + ".gci",
                    n_host = "8P-GFZE-" + ghost_nat_name + ".gci";
  write_file(cp / g_host, gcon);
  write_file(cp / h_host, hcon);
  write_file(cp / n_host, hnat);
  card::take_recovery_events();
  card::set_save_check(card_check);
  CARDInit();
  DVDDiskID id{};
  std::memcpy(id.gameName, "GFZE", 4);
  std::memcpy(id.company, "8P", 2);
  CARDSetDiskID(0, &id);
  static uint8_t work[CARD_WORKAREA_SIZE];
  CHECK(CARDMount(0, work, nullptr) == CARD_RESULT_READY);
  CARDFileInfo fi;
  CHECK(CARDOpen(0, "f_zero.dat", &fi) == CARD_RESULT_NOFILE);
  CHECK(CARDOpen(0, ghost_con_name.c_str(), &fi) == CARD_RESULT_NOFILE);
  CHECK(CARDOpen(0, ghost_nat_name.c_str(), &fi) == CARD_RESULT_READY);
  CARDClose(&fi);
  CARDUnmount(0);
  int console_events = 0;
  for (const card::RecoveryEvent& ev : card::take_recovery_events())
    if (ev.console_file && ev.kind == card::RecoveryEvent::Kind::kNotRepaired) console_events++;
  CHECK(console_events == 2);
  card::shutdown();
  card::set_save_check(nullptr);
  CHECK(!fs::exists(cp / g_host) && read_file(cp / (g_host + ".bad")) == gcon);
  CHECK(!fs::exists(cp / h_host) && read_file(cp / (h_host + ".bad")) == hcon);
  CHECK(read_file(cp / n_host) == hnat);
}

// Files whose length does not fit their kind (the checksum right): refused, nothing read or written outside.
static void test_lengths() {
  struct Case {
    int kind;
    std::string name;
    size_t blocks;
    int want;
  };
  const char* emblem_big = "fze05000050000000012F00F00D.dat";    // 0x5000 bytes: more than 3 blocks hold
  const char* emblem_zero = "fze00000000000000012F00F00D.dat";   // no bytes
  const char* emblem_lower = "fze02a0002a000000012F00F00D.dat";  // lower-case digits: no name of the game's
  const char* replay_big = "fzr0000400001F002F00BEEF.dat";       // 0x4000 bytes in 3 blocks (room 0x3FA0)
  const Case cases[] = {
      {kGame, "f_zero.dat", 1, SAVE_IMPORT_DAMAGED},     {kGame, "f_zero.dat", 3, SAVE_IMPORT_DAMAGED},
      {kGame, "f_zero.dat", 5, SAVE_IMPORT_DAMAGED},     {kGarage, "fzc.dat", 1, SAVE_IMPORT_DAMAGED},
      {kGarage, "fzc.dat", 17, SAVE_IMPORT_DAMAGED},     {kGarage, "fzc.dat", 19, SAVE_IMPORT_DAMAGED},
      {kGhost, file_name(kGhost, 4, 0), 1, SAVE_IMPORT_DAMAGED}, {kGhost, file_name(kGhost, 4, 0), 2, SAVE_IMPORT_DAMAGED},
      {kGhost, file_name(kGhost, 4, 0), 4, SAVE_IMPORT_DAMAGED}, {kEmblem, emblem_big, 3, SAVE_IMPORT_DAMAGED},
      {kEmblem, emblem_zero, 3, SAVE_IMPORT_DAMAGED},    {kEmblem, emblem_lower, 3, SAVE_IMPORT_NOT_A_SAVE},
      {kEmblem, file_name(kEmblem, 4, 0x2000), 1, SAVE_IMPORT_DAMAGED}, {kReplay, replay_big, 3, SAVE_IMPORT_DAMAGED},
      {kReplay, file_name(kReplay, 4, 0x3F80), 1, SAVE_IMPORT_DAMAGED},
  };
  for (const Case& c : cases) {
    Bytes f(kEntry + c.blocks * kBlock, 0x5A);
    card::DirEntry e;
    std::memcpy(e.gameName, "GFZE", 4);
    std::memcpy(e.company, "8P", 2);
    std::memcpy(e.fileName, c.name.data(), std::min(c.name.size(), sizeof e.fileName));
    e.length = static_cast<u16>(c.blocks);
    card::encode_header(e, f.data());
    f[kEntry + 2] = static_cast<uint8_t>(c.kind);
    f[kEntry + 3] = version_of(c.kind);
    set_checksum(f, true);
    const int v = convert_guarded(f);
    if (v != c.want) std::fprintf(stderr, "length case %s, %zu blocks: verdict %d\n", c.name.c_str(), c.blocks, v);
    CHECK(v == c.want);
  }
}

// 6. Seeded mutations of a valid file of each kind, the checksum recomputed after most of them: no crash, no access
// outside the input and output, every result converted or refused.
static void test_mutations() {
  uint32_t x = 12345;
  auto rnd = [&x](uint32_t n) {
    x = x * 1103515245u + 12345u;
    return n ? (x >> 8) % n : 0u;
  };
  int converted = 0, refused = 0;
  for (int kind = kGame; kind <= kReplay; kind++) {
    const size_t size = payload_size(kind);
    const Bytes base = console_gci(kind, make_plain(kind, 50 + kind, size), file_name(kind, 5, size));
    for (int n = 0; n < 400; n++) {
      Bytes f = base;
      switch (rnd(4)) {
        case 0: {  // truncated at a block, the length field sometimes kept, sometimes made consistent
          const size_t blocks = rnd(static_cast<uint32_t>((f.size() - kEntry) / kBlock));
          f.resize(rnd(3) == 0 ? rnd(static_cast<uint32_t>(f.size())) : kEntry + blocks * kBlock);
          if (f.size() >= kEntry && rnd(2)) {
            f[0x38] = static_cast<uint8_t>(blocks >> 8);
            f[0x39] = static_cast<uint8_t>(blocks);
          }
          break;
        }
        case 1: {  // the length field and the file size changed together
          const size_t blocks = 1 + rnd(24);
          f.resize(kEntry + blocks * kBlock, 0x33);
          f[0x38] = static_cast<uint8_t>(blocks >> 8);
          f[0x39] = static_cast<uint8_t>(blocks);
          break;
        }
        case 2: {  // bytes of the entry (the name, the codes, the length) changed
          for (uint32_t k = 1 + rnd(4); k-- > 0;) f[rnd(kEntry)] = static_cast<uint8_t>(rnd(256));
          break;
        }
        default: {  // bytes of the header and the payload changed
          for (uint32_t k = 1 + rnd(8); k-- > 0;) {
            const size_t at = kEntry + rnd(static_cast<uint32_t>(f.size() - kEntry));
            f[at] = static_cast<uint8_t>(rnd(256));
          }
          break;
        }
      }
      if (f.size() > kEntry + 2 && rnd(8) != 0) set_checksum(f, true);  // most mutants keep a valid checksum
      const int v = convert_guarded(f);
      CHECK(v >= SAVE_IMPORT_OK && v <= SAVE_IMPORT_UNCLEAR_ORDER);
      (v == SAVE_IMPORT_OK ? converted : refused)++;
    }
  }
  std::printf("mutations: %d converted, %d refused\n", converted, refused);
  CHECK(converted > 0 && refused > 0);
  // a name of 32 characters without its end, a length of 0, a size that is no multiple of a block
  Bytes f = console_gci(kGhost, make_plain(kGhost, 60, payload_size(kGhost)), file_name(kGhost, 6, 0));
  std::memset(&f[8], 'g', 32);
  set_checksum(f, true);
  CHECK(convert_guarded(f) == SAVE_IMPORT_NOT_A_SAVE);
  f[0x38] = f[0x39] = 0;
  CHECK(convert_guarded(f) == SAVE_IMPORT_NOT_GCI);
  f.resize(f.size() - 100);
  CHECK(convert_guarded(f) == SAVE_IMPORT_NOT_GCI);
  CHECK(convert_guarded(Bytes()) == SAVE_IMPORT_NOT_GCI);
}

// A formatted 4 Mbit memory card image (blocks 0-4: header, two directories, two block tables).
static Bytes card_image() {
  Bytes img(512 * 1024, 0);
  auto sums = [](const uint8_t* p, size_t n, uint8_t* out) {
    uint32_t a = 0, b = 0;
    for (size_t i = 0; i + 1 < n; i += 2) {
      const uint32_t w = be16(p + i);
      a = (a + w) & 0xFFFF;
      b = (b + (~w & 0xFFFF)) & 0xFFFF;
    }
    if (a == 0xFFFF) a = 0;
    if (b == 0xFFFF) b = 0;
    out[0] = static_cast<uint8_t>(a >> 8);
    out[1] = static_cast<uint8_t>(a);
    out[2] = static_cast<uint8_t>(b >> 8);
    out[3] = static_cast<uint8_t>(b);
  };
  for (int d = 1; d <= 2; d++) {
    uint8_t* dir = &img[d * kBlock];
    std::memset(dir, 0xFF, kBlock - 0x40);
    sums(dir, 0x1FFC, dir + 0x1FFC);
  }
  for (int t = 3; t <= 4; t++) {
    uint8_t* bat = &img[t * kBlock];
    bat[0x08] = 0x00;
    bat[0x09] = 59;  // free blocks
    bat[0x0B] = 4;   // last allocated
    sums(bat + 4, kBlock - 4, bat);
  }
  return img;
}

// 5. Refusals, each with its verdict; through the walk the card folder stays as it was.
static void test_refusals(const fs::path& save) {
  const size_t gsize = payload_size(kGame);
  const Bytes plain = make_plain(kGame, 70, gsize);
  const Bytes good = console_gci(kGame, plain, "f_zero.dat");
  std::vector<std::pair<std::string, Bytes>> files;
  std::vector<int> want;
  auto add = [&](const std::string& name, Bytes b, int verdict) {
    files.emplace_back(name, std::move(b));
    want.push_back(verdict);
  };
  add("truncated.gci", Bytes(good.begin(), good.begin() + 64 + 100), SAVE_IMPORT_NOT_GCI);
  {
    Bytes b = good;
    b[0x39] = 3;  // 3 blocks in the entry, 4 in the file
    add("length.gci", b, SAVE_IMPORT_NOT_GCI);
  }
  {
    Bytes b = good;
    std::memset(&b[8], 0, 32);
    add("noname.gci", b, SAVE_IMPORT_NOT_GCI);
  }
  add("japan.gci", console_gci(kGame, plain, "f_zero.dat", "GFZJ"), SAVE_IMPORT_OTHER_REGION);
  add("europe.gci", console_gci(kGame, plain, "f_zero.dat", "GFZP"), SAVE_IMPORT_OTHER_REGION);
  add("other.gci", console_gci(kGame, plain, "f_zero.dat", "GALE"), SAVE_IMPORT_OTHER_GAME);
  {
    Bytes b = good;
    b[4] = '0';
    b[5] = '1';
    add("maker.gci", b, SAVE_IMPORT_OTHER_GAME);
  }
  {
    Bytes b = good;
    b[kEntry + kHeader + 0x300] ^= 0x10;
    add("checksum.gci", b, SAVE_IMPORT_DAMAGED);
  }
  add("version.gci", gci_file(kGame, "GFZE", "f_zero.dat", 0x0A, console_payload(kGame, plain), true),
      SAVE_IMPORT_OTHER_VERSION);
  add("type.gci", gci_file(kGhost, "GFZE", "f_zero.dat", 0x0B, console_payload(kGame, plain), true),
      SAVE_IMPORT_NOT_A_SAVE);
  add("tmp.gci", console_gci(kGame, plain, "f_zero.000"), SAVE_IMPORT_NOT_A_SAVE);
  {
    Bytes debug = gci_file(0, "GFZE", "f_zero_debug.dat", 3, Bytes(4, 7), true);
    add("debug.gci", debug, SAVE_IMPORT_NOT_A_SAVE);
  }
  {
    Bytes gcs = good;
    std::memcpy(gcs.data(), "GCSAVE", 6);
    add("save.gcs", gcs, SAVE_IMPORT_CONTAINER);
    Bytes sav = good;
    std::memcpy(sav.data(), "DATELGC_SAVE", 12);
    add("save.sav", sav, SAVE_IMPORT_CONTAINER);
  }
  add("card.raw", card_image(), SAVE_IMPORT_CONTAINER);
  add("native.gci", gci_file(kGame, "GFZE", "f_zero.dat", 0x0B, native_payload(kGame, plain), false),
      SAVE_IMPORT_ALREADY_NATIVE);
  add("notes.txt", Bytes{'h', 'e', 'l', 'l', 'o'}, SAVE_IMPORT_NOT_GCI);
  std::vector<std::string> paths;
  const fs::path in = save.parent_path() / "refused";
  for (size_t i = 0; i < files.size(); i++) {
    const int v = identify(files[i].second);
    if (v != want[i]) std::fprintf(stderr, "refusal %s: verdict %d, expected %d\n", files[i].first.c_str(), v, want[i]);
    CHECK(v == want[i]);
    write_file(in / files[i].first, files[i].second);
    paths.push_back(storage::to_utf8(in / files[i].first));
  }
  // through the walk: nothing imported, the card folder as it was
  set_slot_a(save, "card_a");
  ScriptUi ui;
  ui.reset({"Import", "OK"});
  int r = fzgx::app::import_saves(ui, storage::to_utf8(save), {paths[0]});  // a new card: nothing made
  CHECK(r == 3);
  CHECK(!fs::exists(save / "card_a"));
  ScriptUi ui1;
  ui1.reset({"Import", "OK"});
  CHECK(fzgx::app::import_saves(ui1, storage::to_utf8(save), {storage::to_utf8(in / "japan.gci")}) == 3);
  write_file(save / "card_a" / "8P-GFZE-filler1.gci", filler(1, 1));
  const auto before = snapshot(save / "card_a");
  ui.reset({"Import", "OK"});
  r = fzgx::app::import_saves(ui, storage::to_utf8(save), paths);
  CHECK(r == 3);
  CHECK(snapshot(save / "card_a") == before);
  CHECK(ui.texts.size() == 1 && ui.said("Nothing was imported:") && ui.said("Japanese version") &&
        ui.said("European version") && ui.said("export the save as .gci first") &&
        ui.said("already a Project Zero save") && ui.said("damaged (its checksum does not match)") &&
        ui.said("holds no save to import") && ui.said("another version of the game") &&
        ui.said("not a GameCube save file") && ui.said("another game (GALE)"));
  CHECK(ui.titles.size() == 1 && ui.titles[0] == "Project Zero - import saves (experimental)");
}

// 7 + 8. The walk: a new card, replacing (with a backup), already there, no room, 127 files, the card mounted, no
// card in Slot A, Cancel, the same save twice; exit codes 0 / 1 / 3.
static void test_walk(const fs::path& save) {
  const std::string sd = storage::to_utf8(save);
  const fs::path in = save.parent_path() / "walk";
  const size_t gsize = payload_size(kGame);
  write_file(in / "game1.gci", console_gci(kGame, make_plain(kGame, 80, gsize), "f_zero.dat"));
  write_file(in / "game2.gci", console_gci(kGame, make_plain(kGame, 81, gsize), "f_zero.dat"));
  const std::string ghost_name = file_name(kGhost, 7, 0);
  write_file(in / "ghost.gci", console_gci(kGhost, make_plain(kGhost, 82, payload_size(kGhost)), ghost_name));
  write_file(in / "ghost copy.gci", read_file(in / "ghost.gci"));
  write_file(in / "garage.gci", console_gci(kGarage, make_plain(kGarage, 83, payload_size(kGarage)), "fzc.dat"));
  auto p = [&](const char* name) { return storage::to_utf8(in / name); };

  // a new card folder becomes a card; the game data gets its serial number
  set_slot_a(save, "card_new");
  const fs::path cn = save / "card_new";
  ScriptUi ui;
  ui.reset({"Import", "OK"});
  CHECK(fzgx::app::import_saves(ui, sd, {p("game1.gci"), p("ghost.gci")}) == 0);
  CHECK(ui.texts.size() == 1 && ui.said("Imported onto memory card A:") && ui.said("your game data") &&
        ui.said(": added"));
  const uint64_t serial = card_ini_serial(cn);
  CHECK(serial != 0);
  const Bytes g1 = read_file(cn / "8P-GFZE-f_zero.dat.gci");
  CHECK(save_import_game_serial(g1.data(), g1.size()) == serial);
  CHECK(check_game_file(g1) == 1);
  CHECK(fs::exists(cn / ("8P-GFZE-" + ghost_name + ".gci")));
  // the card is the game's: a mount reads both saves, the game data's serial number is the card's
  {
    CARDInit();
    DVDDiskID id{};
    std::memcpy(id.gameName, "GFZE", 4);
    std::memcpy(id.company, "8P", 2);
    CARDSetDiskID(0, &id);
    static uint8_t work[CARD_WORKAREA_SIZE];
    CHECK(CARDMount(0, work, nullptr) == CARD_RESULT_READY);
    u64 mounted = 0;
    CHECK(CARDGetSerialNo(0, &mounted) == CARD_RESULT_READY && mounted == serial);
    CARDFileInfo fi;
    CHECK(CARDOpen(0, "f_zero.dat", &fi) == CARD_RESULT_READY);
    CARDClose(&fi);
    // while the game has the card mounted: refused, nothing written
    const auto before = snapshot(cn);
    ui.reset({"Import", "OK"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("game2.gci")}) == 3);
    CHECK(ui.said("The game is using memory card A right now"));
    CHECK(snapshot(cn) == before);
    CARDUnmount(0);
    card::shutdown();
  }
  // replacing: one question first; Cancel writes nothing
  {
    const auto before = snapshot(save);
    ui.reset({"Cancel"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("game2.gci"), p("garage.gci")}) == 3);
    CHECK(ui.texts.size() == 1 && ui.said("This replaces:\n- your game data") && !ui.said("garage"));
    CHECK(snapshot(save) == before);
  }
  ui.reset({"Import", "OK"});
  CHECK(fzgx::app::import_saves(ui, sd, {p("game2.gci"), p("garage.gci")}) == 0);
  CHECK(ui.texts.size() == 2 && ui.said("replaced (the one before is kept as a backup)"));
  const Bytes g2 = read_file(cn / "8P-GFZE-f_zero.dat.gci");
  CHECK(g2 != g1 && save_import_game_serial(g2.data(), g2.size()) == serial);
  {
    const card::SaveBackups sb = card::backups_of(storage::to_utf8(cn), "8P-GFZE-f_zero.dat.gci");
    CHECK(!sb.versions.empty() && read_file(storage::from_utf8(sb.versions[0].path)) == g1);
  }
  // the same again: already on the card, nothing written
  {
    std::error_code tec;
    const auto time = fs::last_write_time(cn / "8P-GFZE-f_zero.dat.gci", tec);
    ui.reset({"Import", "OK"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("game2.gci")}) == 0);
    CHECK(ui.texts.size() == 1 && ui.said("already on the card"));
    CHECK(!tec && fs::last_write_time(cn / "8P-GFZE-f_zero.dat.gci", tec) == time && !tec);
    CHECK(read_file(cn / "8P-GFZE-f_zero.dat.gci") == g2);
  }
  // the same save chosen twice: once imported, once refused
  ui.reset({"Import", "OK"});
  CHECK(fzgx::app::import_saves(ui, sd, {p("ghost.gci"), p("ghost copy.gci"), p("game2.gci")}) == 1);
  CHECK(ui.said("the same save was chosen twice") && ui.said("Not imported:"));

  // no room: a 4 Mbit card (59 blocks) with 57 used
  {
    const fs::path small = save / "card_small";
    write_text(small / "card.ini", "serial = 0123456789ABCDEF\nencoding = ansi\nsize_mbit = 4\n");
    write_file(small / "8P-GFZE-filler1.gci", filler(1, 57));
    set_slot_a(save, "card_small");
    const auto before = snapshot(small);
    ui.reset({"Import", "OK"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("game1.gci")}) == 3);
    CHECK(ui.said("There is not enough room for it on memory card A"));
    CHECK(snapshot(small) == before);
  }
  // 127 files already
  {
    const fs::path full = save / "card_full";
    write_text(full / "card.ini", "serial = 0123456789ABCDEE\nencoding = ansi\nsize_mbit = 128\n");
    for (int i = 0; i < 127; i++) write_file(full / ("8P-GFZE-filler" + std::to_string(i) + ".gci"), filler(i, 1));
    set_slot_a(save, "card_full");
    ui.reset({"Import", "OK"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("ghost.gci")}) == 3);
    CHECK(ui.said("There is not enough room"));
    CHECK(!fs::exists(full / ("8P-GFZE-" + ghost_name + ".gci")));
  }
  // a card.ini without a serial number gets one (the old one kept aside); one with a serial keeps it
  {
    const fs::path odd = save / "card_odd";
    write_text(odd / "card.ini", "encoding = ansi\nsize_mbit = 16\n");
    set_slot_a(save, "card_odd");
    ui.reset({"Import", "OK"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("game1.gci")}) == 0);
    const uint64_t s = card_ini_serial(odd);
    CHECK(s != 0 && fs::exists(odd / "card.ini.bad"));
    const Bytes g = read_file(odd / "8P-GFZE-f_zero.dat.gci");
    CHECK(save_import_game_serial(g.data(), g.size()) == s);
    const fs::path half = save / "card_half";  // a serial number, the rest missing: kept
    write_text(half / "card.ini", "serial = 00000000CAFEF00D\n");
    set_slot_a(save, "card_half");
    ui.reset({"Import", "OK"});
    CHECK(fzgx::app::import_saves(ui, sd, {p("game1.gci")}) == 0);
    const Bytes h = read_file(half / "8P-GFZE-f_zero.dat.gci");
    CHECK(save_import_game_serial(h.data(), h.size()) == 0xCAFEF00Dull);
  }
  // no card in Slot A
  set_slot_a(save, "none");
  ui.reset({"OK"});
  CHECK(fzgx::app::import_saves(ui, sd, {p("game1.gci")}) == 3);
  CHECK(ui.said("There is no memory card in Slot A"));
  // nothing chosen
  set_slot_a(save, "card_new");
  ui.reset({"OK"});
  CHECK(fzgx::app::import_saves(ui, sd, {}) == 3);
}

int main() {
  const fs::path root = fs::temp_directory_path() / "fzgx_test_save_import";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "data" / "sys");
  Bytes boot(sizeof(DVDDiskID), 0);  // the disc's game code for the game's check (save_check.c)
  std::memcpy(boot.data(), "GFZE8P", 6);
  write_file(root / "data" / "sys" / "boot.bin", boot);
  const fs::path save = root / "save";
  fs::create_directories(save);
  fzgx::port::InitOptions opt;
  opt.data_dir = storage::to_utf8(root / "data");
  opt.save_dir = storage::to_utf8(save);
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  fzgx::port::init(opt);

  test_every_kind();
  test_game_spots();
  test_serial_and_gate();
  test_palindromes();
  test_lengths();
  test_mutations();
  test_refusals(save);
  test_walk(save);
  test_card_palindromes(save);

  if (failures) {
    std::printf("%d failures\n", failures);
    return 1;
  }
  std::printf("ok\n");
  return 0;
}
