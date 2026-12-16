// Importing saves of a GameCube or Dolphin onto the memory card in Slot A (see save_import_walk.h).
#include "save_import_walk.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "card/card_internal.h"
#include "card/storage.h"
#include "save_import.h"

// The game's words for a file of its memory card (save_check.c).
extern "C" void save_describe_game_file(const uint8_t game_name[4], const uint8_t company[2], const char* file_name,
                                        const uint8_t* data, size_t size, char* out, size_t out_size);

namespace fzgx::app {

namespace {

namespace card = fzgx::port::card;
namespace storage = fzgx::port::storage;
namespace fs = std::filesystem;
using Ui = card::notice::Ui;

constexpr const char* kTitle = "Project Zero - import saves (experimental)";

// One file the player chose.
struct Item {
  std::string path;            // as given (UTF-8)
  std::string shown;           // its file name, for the messages
  std::vector<uint8_t> bytes;  // the file
  int verdict = SAVE_IMPORT_NOT_GCI;
  SaveImportInfo info{};
  std::string reason;           // refused: why, in the player's words ("" = it can be imported)
  std::vector<uint8_t> out;     // converted
  std::string what;             // the save in the player's words
  bool replaces = false;        // it replaces a save of the card with other contents
  std::string host;             // imported as
  card::ImportOutcome outcome = card::ImportOutcome::kAdded;
};

// A path as the player's file manager writes it.
std::string shown_path(const fs::path& p) { return storage::to_utf8(p.lexically_normal().make_preferred()); }

// Reads at most SAVE_IMPORT_READ_MAX bytes (a larger file is no save: refused as such); false if it cannot be read.
bool read_capped(const std::string& path, std::vector<uint8_t>& bytes) {
  std::ifstream in(storage::from_utf8(path), std::ios::binary);
  if (!in) return false;
  bytes.assign(SAVE_IMPORT_READ_MAX + 1, 0);
  in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (in.bad()) return false;
  bytes.resize(static_cast<size_t>(in.gcount()));
  return true;
}

std::string reason_of(int verdict, const SaveImportInfo& info) {
  switch (verdict) {
    case SAVE_IMPORT_CONTAINER: {
      const char* kind = info.container == 1   ? "a GameShark (.gcs)"
                         : info.container == 2 ? "a MaxDrive (.sav)"
                                               : "a whole memory card";
      return std::string("this is ") + kind +
             " file: only single saves in the .gci format can be imported; export the save as .gci first (for "
             "example with Dolphin's Memory Card Manager)";
    }
    case SAVE_IMPORT_OTHER_GAME:
      if (!info.game[0]) return "this is a save of another game";
      return std::string("this is a save of another game (") + info.game +
             (std::strcmp(info.maker, "8P") != 0 ? std::string(", maker ") + info.maker : std::string()) + ")";
    case SAVE_IMPORT_OTHER_REGION:
      return std::string("this save is from the ") + (info.game[3] == 'J' ? "Japanese" : "European") +
             " version of F-Zero GX: only saves of the US version can be imported";
    case SAVE_IMPORT_NOT_A_SAVE:
      return std::string("this F-Zero GX file (") + info.name + ") holds no save to import";
    case SAVE_IMPORT_DAMAGED:
      return std::string("this save is damaged (") + (info.damage ? info.damage : "its checksum does not match") +
             "): the game would not load it either";
    case SAVE_IMPORT_OTHER_VERSION: return "this save was made by another version of the game";
    case SAVE_IMPORT_ALREADY_NATIVE:
      return "this is already a Project Zero save: copy it into a memory card folder instead";
    case SAVE_IMPORT_UNCLEAR_ORDER:
      return "it cannot be told whether this is a save of a GameCube or Dolphin or a Project Zero save (its checksum "
             "reads the same both ways), so it is not imported";
    default: return "this is not a GameCube save file (.gci)";
  }
}

// The GCI directory name of a file (game code, maker code, file name): one save of a card.
bool same_name(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  return std::memcmp(a.data(), b.data(), 6) == 0 && std::memcmp(a.data() + 8, b.data() + 8, CARD_FILENAME_MAX) == 0;
}

// Converts `it` for the card with serial number `serial`, the game data with the stick calibration of the card's game
// data now (save_import.h); the save in the player's words; whether it replaces the card's file of its name.
void convert(Item& it, const std::string& card_dir, uint64_t serial) {
  std::vector<uint8_t> current;
  card::card_file_like(card_dir, it.bytes, current);
  it.out.assign(it.bytes.size(), 0);
  save_import_convert(it.bytes.data(), it.bytes.size(), serial, current.empty() ? nullptr : current.data(),
                      current.size(), it.out.data());
  char words[160] = "";
  save_describe_game_file(it.out.data(), it.out.data() + 4, reinterpret_cast<const char*>(it.out.data() + 8),
                          it.out.data() + card::kGciHeaderSize, it.out.size() - card::kGciHeaderSize, words,
                          sizeof words);
  it.what = words[0] ? words : "the save \"" + std::string(it.info.name) + "\"";
  it.replaces = !current.empty() &&
                (current.size() != it.out.size() ||
                 std::memcmp(current.data() + card::kGciHeaderSize, it.out.data() + card::kGciHeaderSize,
                             it.out.size() - card::kGciHeaderSize) != 0);
}

// A message with [OK] (and [Saves Folder] when `folder` is given), until the player chooses OK.
void tell(Ui& ui, Ui::Kind kind, const std::string& text, const std::string& folder) {
  for (;;) {
    std::vector<std::string> buttons = {"OK"};
    if (!folder.empty()) buttons.push_back("Saves Folder");
    if (ui.ask(kind, kTitle, text, buttons, 0, 0) != 1) return;
    ui.open_folder(folder);
  }
}

void line(const std::string& text) {
  std::printf("import: %s\n", text.c_str());
  std::fflush(stdout);
}

}  // namespace

int import_saves(Ui& ui, const std::string& save_dir, const std::vector<std::string>& files) {
  // 1. not while the game runs on these saves
  if (card::session_running_elsewhere()) {
    line("refused: the game is running on these saves");
    tell(ui, Ui::Kind::kError, "The game is running on these saves. Close it, then import again.", "");
    return 3;
  }
  // 2. the card in Slot A
  card::SlotSettings slots;
  card::load_slot_settings(save_dir, slots);
  const std::string slot_a = storage::trim(slots.slot[0]);
  if (slot_a.empty() || storage::lower(slot_a) == "none") {
    line("refused: there is no memory card in Slot A");
    tell(ui, Ui::Kind::kError,
         "There is no memory card in Slot A. Choose a folder for Slot A on the Saves page first.", "");
    return 3;
  }
  fs::path dir = storage::from_utf8(slot_a);
  if (dir.is_relative()) dir = storage::from_utf8(save_dir) / dir;
  const std::string card_dir = storage::to_utf8(dir);
  const std::string where = card::card_label(0, card_dir);
  uint64_t serial = 0;
  std::string error;
  if (!card::card_serial(card_dir, serial, error, false)) {  // (the serial number now, nothing written)
    line("refused: " + error);
    tell(ui, Ui::Kind::kError, error, "");
    return 3;
  }

  // 3. each file read and identified; a save chosen twice is imported once
  std::vector<Item> items(files.size());
  for (size_t i = 0; i < files.size(); i++) {
    Item& it = items[i];
    it.path = files[i];
    it.shown = storage::to_utf8(storage::from_utf8(files[i]).filename());
    if (!read_capped(it.path, it.bytes)) {
      it.reason = "it cannot be read";
      continue;
    }
    it.verdict = it.bytes.size() > SAVE_IMPORT_READ_MAX
                     ? SAVE_IMPORT_NOT_GCI
                     : save_import_identify(it.bytes.data(), it.bytes.size(), &it.info);
    if (it.verdict != SAVE_IMPORT_OK) {
      it.reason = reason_of(it.verdict, it.info);
      continue;
    }
    for (size_t j = 0; j < i && it.reason.empty(); j++)
      if (items[j].reason.empty() && same_name(items[j].bytes, it.bytes)) it.reason = "the same save was chosen twice";
    if (it.reason.empty()) convert(it, card_dir, serial);
  }

  // 4. one question when saves of the card would be replaced
  std::string replaced;
  for (const Item& it : items)
    if (it.reason.empty() && it.replaces) replaced += "\n- " + it.what;
  if (!replaced.empty()) {
    const std::string text = "Import onto " + where + "?\n" + shown_path(dir) + "\n\nThis replaces:" + replaced +
                             "\n\nThe files there now are kept as backups: \"Restore an earlier version...\" on the "
                             "Saves page puts them back.";
    if (ui.ask(Ui::Kind::kWarning, kTitle, text, {"Import", "Cancel"}, 0, 1) != 0) {
      for (const Item& it : items) line(it.path + ": not imported (cancelled)");
      return 3;
    }
  }

  // 5. the card (a new folder becomes one), then each file converted for it and placed
  bool any_ok = false;
  for (const Item& it : items) any_ok = any_ok || it.reason.empty();
  if (any_ok && !card::card_serial(card_dir, serial, error, true)) {
    line("refused: " + error);
    tell(ui, Ui::Kind::kError, error, "");
    return 3;
  }
  int imported = 0, refused = 0;
  std::string done, not_done;
  for (Item& it : items) {
    if (it.reason.empty()) {
      convert(it, card_dir, serial);  // (with the card's serial number now)
      if (!card::import_file(card_dir, it.out, it.outcome, it.host, error)) it.reason = error;
    }
    if (!it.reason.empty()) {
      refused++;
      line(it.path + ": refused: " + it.reason);
      not_done += "\n- " + it.shown + ": " + it.reason;
      continue;
    }
    imported++;
    const char* how = it.outcome == card::ImportOutcome::kAdded      ? "added"
                      : it.outcome == card::ImportOutcome::kReplaced ? "replaced"
                                                                     : "already there";
    line(it.path + ": imported as " + it.host + " (" + how + ")");
    done += "\n- " + it.what + ": " +
            (it.outcome == card::ImportOutcome::kAdded      ? "added"
             : it.outcome == card::ImportOutcome::kReplaced ? "replaced (the one before is kept as a backup)"
                                                            : "already on the card");
  }

  // 6. the result
  std::string text;
  if (imported) text += "Imported onto " + where + ":\n" + shown_path(dir) + done;
  if (refused) text += std::string(imported ? "\n\n" : "") + (imported ? "Not imported:" : "Nothing was imported:") +
                       not_done;
  if (text.empty()) text = "No file was chosen.";
  tell(ui, refused ? Ui::Kind::kWarning : Ui::Kind::kInfo, text, imported ? shown_path(dir) : "");
  return imported == 0 ? 3 : refused ? 1 : 0;
}

}  // namespace fzgx::app
