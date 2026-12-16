// Test tool for the save import (tests/cmake/v0100_import.cmake; not a test itself, not part of the program):
//
//   save_import_tool make <game|ghost|garage|emblem|replay> OUT [--seed N] [--serial HEX] [--region GFZE|GFZJ|GFZP]
//       a console save (a GameCube's or Dolphin's .gci) made by the test's own writer (save_import_console.h): every
//       byte a distinct non-zero value from the seed, then the console's byte order; --serial: the game data's card
//       serial number, --region: the game code
//   save_import_tool export NATIVE.gci OUT [--serial HEX] [--equal-checksum]
//       a save of the port -> the console's format, by the same writer (not the converter's tables backwards); the two
//       checksum bytes are made to differ (two padding bytes changed), with --equal-checksum to be equal instead (a
//       checksum that reads the same in both byte orders)
//   save_import_tool set-frames NATIVE.gci N OUT
//       a ghost of the port with its frame count set to N (0..65535; the stream is left as it is), the checksum stored
//       anew in the port's order; refused when its two checksum bytes would be equal after trying the padding (such a
//       file is decided by its contents, docs/INPUT_AND_SAVES.md), so the card's check takes it as the port's file
//   save_import_tool import SAVE_DIR FILE... [--answer import|cancel] [--data DIR]
//       the import onto the card in Slot A of SAVE_DIR (src/app/save_import_walk.h) with scripted answers: every
//       message is printed with its buttons and the answer (OK for messages without a choice); the exit code is the
//       walk's (0, 1, 3)
//   save_import_tool check PATH [--data DIR]
//       PATH a save folder (the cards in its slots), a card folder or a .gci file: each save's verdict from the game's
//       check (intact, console = a GameCube / Dolphin save, damaged, other) and, for game data, its progress as the
//       development command !unlocks prints it
//   save_import_tool table
//       the converter's field tables (tools/test/check_save_import_layout.py)
//
// The disc's game code for the game's check: the extracted data of --data, else a made-up one (GFZE, in a folder of
// the system's temporary files that the tool writes).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "card/card_internal.h"
#include "card/notice.h"
#include "card/storage.h"
#include "port.h"
#include "save_import.h"
#include "save_import_console.h"
#include "save_import_walk.h"

extern "C" int save_check_game_file(const uint8_t game_name[4], const uint8_t company[2], const char* file_name,
                                    const uint8_t* data, size_t size);
extern "C" void save_describe_game_file(const uint8_t game_name[4], const uint8_t company[2], const char* file_name,
                                        const uint8_t* data, size_t size, char* out, size_t out_size);

namespace fs = std::filesystem;
namespace card = fzgx::port::card;
namespace storage = fzgx::port::storage;
using namespace save_import_test;
using Bytes = std::vector<uint8_t>;

namespace {

int usage() {
  std::fprintf(stderr,
               "usage: save_import_tool make <game|ghost|garage|emblem|replay> OUT [--seed N] [--serial HEX] "
               "[--region GFZE|GFZJ|GFZP]\n"
               "       save_import_tool export NATIVE.gci OUT [--serial HEX] [--equal-checksum]\n"
               "       save_import_tool set-frames NATIVE.gci N OUT\n"
               "       save_import_tool import SAVE_DIR FILE... [--answer import|cancel] [--data DIR]\n"
               "       save_import_tool check PATH [--data DIR]\n"
               "       save_import_tool table\n");
  return 2;
}

int kind_of(const std::string& s) {
  if (s == "game") return kGame;
  if (s == "ghost") return kGhost;
  if (s == "garage") return kGarage;
  if (s == "emblem") return kEmblem;
  if (s == "replay") return kReplay;
  return 0;
}

bool read_file(const std::string& path, Bytes& b) { return storage::read_all(storage::from_utf8(path), b); }
bool write_file(const std::string& path, const Bytes& b) {
  std::error_code ec;
  const fs::path p = storage::from_utf8(path);
  if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
  const bool ok = storage::write_atomic(p, b.data(), b.size());
  storage::wait_pending();
  return ok;
}

// The four parts of the card's serial number in a plain game data (host order).
void set_serial(Bytes& plain, uint64_t serial) {
  const struct {
    size_t at;
    int shift;
  } parts[] = {{0x01A0, 0}, {0x5520, 16}, {0x0000, 32}, {0x0006, 48}};
  for (const auto& p : parts) {
    const uint16_t v = static_cast<uint16_t>(serial >> p.shift);
    std::memcpy(&plain[p.at], &v, 2);
  }
}

// port::init for the import and the game's check: the save folder, the extracted data (or a made-up disc ID).
void init_port(const std::string& save_dir, std::string data_dir) {
  if (data_dir.empty()) {
    const fs::path dir = fs::temp_directory_path() / "fzgx_save_import_tool" / "data";
    std::error_code ec;
    fs::create_directories(dir / "sys", ec);
    Bytes boot(0x20, 0);
    std::memcpy(boot.data(), "GFZE8P", 6);
    storage::write_atomic(dir / "sys" / "boot.bin", boot.data(), boot.size());
    storage::wait_pending();
    data_dir = storage::to_utf8(dir);
  }
  fzgx::port::InitOptions opt;
  opt.data_dir = data_dir;
  opt.save_dir = save_dir;
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  fzgx::port::init(opt);
}

// Every message printed; the confirm box answered with --answer, the others with their first button (OK).
struct PrintUi : card::notice::Ui {
  std::string answer = "import";
  int ask(Kind, const std::string& title, const std::string& text, const std::vector<std::string>& buttons, int,
          int cancel_button) override {
    std::printf("box: %s\n%s\nbuttons:", title.c_str(), text.c_str());
    for (const std::string& b : buttons) std::printf(" [%s]", b.c_str());
    int choice = 0;
    if (std::find(buttons.begin(), buttons.end(), "Import") != buttons.end())
      choice = answer == "cancel" ? cancel_button : 0;
    std::printf("\nanswer: %s\n", buttons.empty() ? "" : buttons[static_cast<size_t>(choice)].c_str());
    std::fflush(stdout);
    return choice;
  }
  void open_folder(const std::string& path) override { std::printf("open folder: %s\n", path.c_str()); }
};

// The payload of a .gci file of a kind (emblems and replays: all after the header).
size_t payload_bytes(int kind, const Bytes& gci) {
  if (kind == kGame || kind == kGhost || kind == kGarage) return payload_size(kind);
  return gci.size() > kEntry + kHeader ? gci.size() - kEntry - kHeader : 0;
}

int cmd_make(const std::vector<std::string>& a) {
  if (a.size() < 2) return usage();
  const int kind = kind_of(a[0]);
  if (!kind) return usage();
  uint32_t seed = 1;
  bool have_serial = false;
  uint64_t serial = 0;
  std::string region = "GFZE";
  for (size_t i = 2; i + 1 < a.size(); i += 2) {
    if (a[i] == "--seed") seed = static_cast<uint32_t>(std::strtoul(a[i + 1].c_str(), nullptr, 0));
    else if (a[i] == "--serial") have_serial = true, serial = std::strtoull(a[i + 1].c_str(), nullptr, 16);
    else if (a[i] == "--region" && a[i + 1].size() == 4) region = a[i + 1];
    else return usage();
  }
  const size_t size = payload_size(kind);
  Bytes plain = make_plain(kind, seed, size);
  if (kind == kGame && have_serial) set_serial(plain, serial);
  const Bytes f = gci_file(kind, region.c_str(), file_name(kind, seed, size), version_of(kind),
                           console_payload(kind, plain), true);
  if (!write_file(a[1], f)) return std::fprintf(stderr, "cannot write %s\n", a[1].c_str()), 1;
  std::printf("made %s: %s (%zu bytes)\n", a[1].c_str(), file_name(kind, seed, size).c_str(), f.size());
  return 0;
}

// Makes the two checksum bytes of the file equal (`equal`) or different by changing its last two padding bytes and
// storing the checksum anew (`big_endian`: the console's order). False when the file has no padding after `payload`
// bytes of payload or no value gives the wanted bytes.
bool shape_checksum(Bytes& f, size_t payload, bool big_endian, bool equal) {
  const size_t end = kEntry + kHeader + payload;
  set_checksum(f, big_endian);
  for (uint32_t v = 0; (f[kEntry] == f[kEntry + 1]) != equal; v++) {
    if (f.size() < end + 2 || v >= 0x10000) return false;
    f[f.size() - 2] = static_cast<uint8_t>(v >> 8);
    f[f.size() - 1] = static_cast<uint8_t>(v);
    set_checksum(f, big_endian);
  }
  return true;
}

int cmd_export(const std::vector<std::string>& a) {
  if (a.size() < 2) return usage();
  bool equal = false;
  std::string serial;
  for (size_t i = 2; i < a.size(); i++) {
    if (a[i] == "--equal-checksum") equal = true;
    else if (a[i] == "--serial" && i + 1 < a.size()) serial = a[++i];
    else return usage();
  }
  Bytes f;
  if (!read_file(a[0], f)) return std::fprintf(stderr, "cannot read %s\n", a[0].c_str()), 1;
  if (save_import_identify(f.data(), f.size(), nullptr) != SAVE_IMPORT_ALREADY_NATIVE)
    return std::fprintf(stderr, "%s is no save of the port\n", a[0].c_str()), 1;
  const int kind = f[kEntry + 2];
  const size_t size = payload_bytes(kind, f);
  Bytes plain = plain_of_native(kind, payload_of(f, size));
  if (kind == kGame && !serial.empty()) set_serial(plain, std::strtoull(serial.c_str(), nullptr, 16));
  const Bytes console = console_payload(kind, plain);
  std::memcpy(&f[kEntry + kHeader], console.data(), console.size());
  // two different checksum bytes (or equal ones with --equal-checksum): the last two padding bytes changed, when there
  // are some
  if (!shape_checksum(f, size, true, equal) && equal)
    return std::fprintf(stderr, "%s: no checksum with two equal bytes\n", a[0].c_str()), 1;
  if (!write_file(a[1], f)) return std::fprintf(stderr, "cannot write %s\n", a[1].c_str()), 1;
  std::printf("exported %s -> %s (checksum bytes %02X %02X)\n", a[0].c_str(), a[1].c_str(), f[kEntry], f[kEntry + 1]);
  return 0;
}

// A ghost of the port whose record says N frames (scenario_ghost_from_card: a count the game never writes, as a console
// ghost read in the wrong byte order).
int cmd_set_frames(const std::vector<std::string>& a) {
  if (a.size() != 3) return usage();
  char* rest = nullptr;
  const unsigned long n = std::strtoul(a[1].c_str(), &rest, 0);
  if (a[1].empty() || *rest != '\0' || n > 0xFFFF) return usage();
  Bytes f;
  if (!read_file(a[0], f)) return std::fprintf(stderr, "cannot read %s\n", a[0].c_str()), 1;
  if (save_import_identify(f.data(), f.size(), nullptr) != SAVE_IMPORT_ALREADY_NATIVE || f[kEntry + 2] != kGhost)
    return std::fprintf(stderr, "%s is no ghost of the port\n", a[0].c_str()), 1;
  const uint16_t count = static_cast<uint16_t>(n);
  std::memcpy(&f[kEntry + kHeader + 0x18], &count, sizeof count);  // MemcardGhostRecord.frame_num, host order
  if (!shape_checksum(f, payload_size(kGhost), false, false))
    return std::fprintf(stderr, "%s: refused, its two checksum bytes stay equal\n", a[0].c_str()), 1;
  if (!write_file(a[2], f)) return std::fprintf(stderr, "cannot write %s\n", a[2].c_str()), 1;
  std::printf("set-frames %s: %u frames -> %s (checksum bytes %02X %02X)\n", a[0].c_str(), static_cast<unsigned>(count),
              a[2].c_str(), f[kEntry], f[kEntry + 1]);
  return 0;
}

int cmd_import(const std::vector<std::string>& a) {
  if (a.empty()) return usage();
  PrintUi ui;
  std::string data;
  std::vector<std::string> files;
  for (size_t i = 1; i < a.size(); i++) {
    if (a[i] == "--answer" && i + 1 < a.size()) ui.answer = a[++i];
    else if (a[i] == "--data" && i + 1 < a.size()) data = a[++i];
    else files.push_back(a[i]);
  }
  if (ui.answer != "import" && ui.answer != "cancel") return usage();
  init_port(a[0], data);
  const int r = fzgx::app::import_saves(ui, a[0], files);
  storage::wait_pending();
  return r;
}

// One save's lines: its verdict from the game's check; for game data its progress.
void check_file(const std::string& shown, const Bytes& f) {
  if (f.size() < kEntry + kHeader) {
    std::printf("%s: not a save\n", shown.c_str());
    return;
  }
  const int r = save_check_game_file(f.data(), f.data() + 4, reinterpret_cast<const char*>(f.data() + 8),
                                     f.data() + kEntry, f.size() - kEntry);
  char words[160] = "";
  save_describe_game_file(f.data(), f.data() + 4, reinterpret_cast<const char*>(f.data() + 8), f.data() + kEntry,
                          f.size() - kEntry, words, sizeof words);
  const char* verdict = r == 1 ? "intact" : r == 2 ? "console" : r == 0 ? "damaged" : "other";
  std::printf("%s: %s (%s)\n", shown.c_str(), verdict, words[0] ? words : "not a save of the game");
  if ((r == 1 || r == 2) && f[kEntry + 2] == kGame && f.size() >= kEntry + kHeader + payload_size(kGame)) {
    const Bytes payload = payload_of(f, payload_size(kGame));
    const Bytes plain = r == 1 ? plain_of_native(kGame, payload) : plain_of_console(kGame, payload);
    std::printf("%s: %s\n", shown.c_str(), unlocks_line(plain.data() + kProgress).c_str());
  }
}

void check_card(const fs::path& dir, const std::string& label) {
  std::vector<fs::path> files;
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(dir, ec))
    if (de.is_regular_file() && storage::lower(storage::to_utf8(de.path().extension())) == ".gci")
      files.push_back(de.path());
  std::sort(files.begin(), files.end());
  for (const fs::path& p : files) {
    Bytes f;
    storage::read_all(p, f);
    check_file(label + "/" + storage::to_utf8(p.filename()), f);
  }
}

int cmd_check(const std::vector<std::string>& a) {
  if (a.empty()) return usage();
  std::string data;
  for (size_t i = 1; i + 1 < a.size(); i += 2) {
    if (a[i] == "--data") data = a[i + 1];
    else return usage();
  }
  const fs::path path = storage::from_utf8(a[0]);
  std::error_code ec;
  if (fs::is_regular_file(path, ec)) {
    init_port(storage::to_utf8(path.parent_path()), data);
    Bytes f;
    if (!storage::read_all(path, f)) return std::fprintf(stderr, "cannot read %s\n", a[0].c_str()), 1;
    check_file(storage::to_utf8(path.filename()), f);
    return 0;
  }
  if (!fs::is_directory(path, ec)) return std::fprintf(stderr, "no such file or folder: %s\n", a[0].c_str()), 1;
  init_port(a[0], data);
  if (!fs::exists(path / "memcard.ini", ec)) {  // a card folder
    check_card(path, storage::to_utf8(path.filename()));
    return 0;
  }
  card::SlotSettings slots;
  card::load_slot_settings(a[0], slots);
  for (int s = 0; s < 2; s++) {
    const std::string folder = storage::trim(slots.slot[s]);
    if (folder.empty() || storage::lower(folder) == "none") continue;
    fs::path dir = storage::from_utf8(folder);
    if (dir.is_relative()) dir = path / dir;
    check_card(dir, s == 0 ? "A" : "B");
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return usage();
  const std::string cmd = argv[1];
  const std::vector<std::string> a(argv + 2, argv + argc);
  if (cmd == "make") return cmd_make(a);
  if (cmd == "export") return cmd_export(a);
  if (cmd == "set-frames") return cmd_set_frames(a);
  if (cmd == "import") return cmd_import(a);
  if (cmd == "check") return cmd_check(a);
  if (cmd == "table" && a.empty()) {
    save_import_print_table(stdout);
    return 0;
  }
  return usage();
}
