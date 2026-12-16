// Damaged-save notices and restoring a save backup by choice (see notice.h).
#include "notice.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "card_internal.h"
#include "port.h"
#include "storage.h"

namespace fs = std::filesystem;

namespace fzgx::port::card::notice {

namespace {

constexpr size_t kPerPage = 4;  // backups offered per message (each one is a button)

std::string capitalized(std::string s) {
  if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
  return s;
}

// A path as the player's file manager writes it (native separators).
std::string shown(const std::string& path) {
  if (path.empty()) return path;
  return storage::to_utf8(storage::from_utf8(path).lexically_normal().make_preferred());
}

std::string size_text(uint64_t bytes) { return std::to_string((bytes + 1023) / 1024) + " KB"; }

std::string version_label(const SaveVersion& v, size_t index) {
  const std::string when = format_card_time(v.time);
  return when.empty() ? "backup " + std::to_string(index + 1) : when;
}

// The parts of a path (drive, root, folder and file names), "." and ".." resolved as text; / and \ alike on Windows.
std::vector<fs::path> parts_of(const std::string& path) {
  std::vector<fs::path> parts;
  for (const fs::path& part : storage::from_utf8(path).lexically_normal())
    if (!part.empty()) parts.push_back(part);  // (a separator at the end gives an empty last part)
  return parts;
}

// Whether two parts of a path name the same thing: on Windows letters in any case ("F:" and "f:").
bool same_part(const fs::path& a, const fs::path& b) {
#ifdef _WIN32
  return storage::lower(storage::to_utf8(a)) == storage::lower(storage::to_utf8(b));
#else
  return a == b;
#endif
}

// Whether `file` of `card_dir` has an intact backup with other data than the file there now.
bool has_other_backup(const std::string& card_dir, const std::string& file) {
  for (const SaveVersion& v : backups_of(card_dir, file).versions)
    if (!v.damaged && !v.current) return true;
  return false;
}

void show_event(Ui& ui, const RecoveryEvent& ev, bool intro) {
  const bool info = storage::lower(ev.file) == "card.ini";
  const std::string what = describe_file(ev.card_dir, ev.file);
  const std::string where = card_label(ev.slot, ev.card_dir);
  std::string text;
  if (intro)
    text +=
        "Project Zero did not end normally the last time it ran (it crashed or was closed by force), so all saves "
        "were checked before the game starts.\n\n";
  std::string title;
  Ui::Kind kind = Ui::Kind::kWarning;
  // A save of a GameCube or Dolphin in the card folder (SaveCheck::kConsoleFile): no damage, but the game cannot read it
  constexpr const char* kConsole = " is a save of a GameCube or Dolphin, which the game cannot read as it is.\n\n";
  constexpr const char* kImport =
      "\n\nTo use it, import it with \"Import .gci files...\" on the launcher's Saves page: that converts it for "
      "Project Zero.";
  if (ev.console_file && ev.kind == RecoveryEvent::Kind::kRestored) {
    title = "Project Zero - GameCube / Dolphin save";
    const std::string when = format_card_time(ev.backup_time);
    text += capitalized(what) + " on " + where + kConsole;
    text += "Its backup" + (when.empty() ? std::string() : " of " + when) +
            " was put back, which the game uses now. The GameCube / Dolphin save is kept as:\n" + shown(ev.kept_as) +
            kImport;
  } else if (ev.console_file) {
    title = "Project Zero - GameCube / Dolphin save";
    text += capitalized(what) + " on " + where + kConsole;
    text += "It was moved aside (not deleted) to:\n" + shown(ev.kept_as) + kImport;
    text += "\n\nThe backups of the saves are in:\n" + shown(ev.backup_dir);
  } else if (ev.kind == RecoveryEvent::Kind::kRestored) {
    title = "Project Zero - save repaired";
    const std::string when = format_card_time(ev.backup_time);
    text += capitalized(what) + " on " + where + " was damaged (" + ev.why + ").\n\n";
    text += "It was repaired automatically from its backup" + (when.empty() ? std::string() : " of " + when) +
            ", which the game uses now. The damaged file is kept as:\n" + shown(ev.kept_as);
  } else {
    title = "Project Zero - damaged save";
    kind = Ui::Kind::kError;
    text += capitalized(what) + " on " + where + " is damaged (" + ev.why +
            ") and could not be repaired: there is no intact backup of it.\n\n";
    if (info) {
      text += "The game will report " + where +
              " as damaged and repair it: the card gets new settings, the saves on it are kept.";
    } else if (ev.card_broken) {
      text += "The game will report " + where +
              " as damaged and check it. The damaged file is then moved aside (not deleted) to:\n" + shown(ev.kept_as) +
              "\nThe other saves on the card are not affected.";
    } else {
      text += "The game will report this save as damaged and offer to delete it.";
      if (!ev.kept_as.empty()) text += " A copy of the damaged file is kept as:\n" + shown(ev.kept_as);
    }
    text += "\n\nThe backups of the saves are in:\n" + shown(ev.backup_dir);
  }
  for (;;) {
    std::vector<std::string> buttons = {"OK"};
    int choose = -1;
    if (!info && has_other_backup(ev.card_dir, ev.file)) {
      choose = static_cast<int>(buttons.size());
      buttons.push_back("Choose another backup...");
    }
    const int open = static_cast<int>(buttons.size());
    buttons.push_back("Saves Folder");
    const int b = ui.ask(kind, title, text, buttons, 0, 0);
    if (b == open) {
      ui.open_folder(shown(ev.card_dir));
      continue;
    }
    if (b == choose && choose >= 0) {
      if (choose_backup(ui, ev.card_dir, ev.file, what)) return;
      continue;  // cancelled: back to the notice
    }
    return;
  }
}

}  // namespace

int show_recovery_events(Ui& ui) {
  const std::vector<RecoveryEvent> events = take_recovery_events();
  bool intro_done = false;
  for (const RecoveryEvent& ev : events) {
    show_event(ui, ev, ev.at_start && !intro_done);
    intro_done = intro_done || ev.at_start;
  }
  return static_cast<int>(events.size());
}

bool choose_backup(Ui& ui, const std::string& card_dir, const std::string& file, const std::string& what) {
  const SaveBackups sb = backups_of(card_dir, file);
  const std::string where = card_label(sb.slot, card_dir);
  std::vector<const SaveVersion*> offer;  // intact, other data than the save now; newest first
  for (const SaveVersion& v : sb.versions)
    if (!v.damaged && !v.current) offer.push_back(&v);
  const std::string title = "Project Zero - choose a backup";
  if (offer.empty()) {
    ui.ask(Ui::Kind::kInfo, title, "There is no other intact backup of " + what + ".", {"OK"}, 0, 0);
    return false;
  }
  for (size_t page = 0;;) {
    const size_t first = page * kPerPage, last = std::min(offer.size(), first + kPerPage);
    std::string text = "Which backup of " + what + " should be restored? The save that is on " + where +
                       " now is kept as a backup first, so nothing is lost.\n\n";
    if (sb.present) {
      const std::string now = format_card_time(sb.time);
      text += "Now on the card: " + (now.empty() ? std::string("a version without a date") : "the version of " + now);
    } else {
      text += "Now on the card: nothing (the save was deleted)";
    }
    text += "\n\nBackups" +
            std::string(offer.size() > kPerPage ? " (" + std::to_string(first + 1) + " to " + std::to_string(last) +
                                                      " of " + std::to_string(offer.size()) + ", newest first)"
                                                : ", newest first") +
            ":";
    std::vector<std::string> buttons;
    for (size_t i = first; i < last; i++) {
      std::string label = version_label(*offer[i], i);
      for (size_t j = first; j < i; j++)  // two versions of the same minute
        if (buttons[j - first].rfind(label, 0) == 0) label += " (" + std::to_string(i - first + 1) + ")";
      text += "\n  " + label + "   " + size_text(offer[i]->size);
      buttons.push_back(label);
    }
    const int older = last < offer.size() ? static_cast<int>(buttons.size()) : -1;
    if (older >= 0) buttons.push_back("Older...");
    const int newer = page > 0 ? static_cast<int>(buttons.size()) : -1;
    if (newer >= 0) buttons.push_back("Newer...");
    const int cancel = static_cast<int>(buttons.size());
    buttons.push_back("Cancel");
    const int b = ui.ask(Ui::Kind::kInfo, title, text, buttons, 0, cancel);
    if (b == older && older >= 0) {
      page++;
      continue;
    }
    if (b == newer && newer >= 0) {
      page--;
      continue;
    }
    if (b < 0 || static_cast<size_t>(b) >= last - first) return false;  // Cancel
    const SaveVersion& v = *offer[first + static_cast<size_t>(b)];
    std::string error;
    if (!restore_version(card_dir, file, v.path, error)) {
      ui.ask(Ui::Kind::kError, "Project Zero - backup not restored", error, {"OK"}, 0, 0);
      return false;
    }
    const std::string when = format_card_time(v.time);
    ui.ask(Ui::Kind::kInfo, "Project Zero - backup restored",
           capitalized(what) + " on " + where + " is now the version " +
               (when.empty() ? std::string("of the backup you chose") : "of " + when) +
               ". The version that was there before is kept as a backup.",
           {"OK"}, 0, 0);
    return true;
  }
}

int restore_walk(Ui& ui, const std::string& save_dir) {
  const std::string title = "Project Zero - restore a save backup";
  if (session_running_elsewhere()) {
    ui.ask(Ui::Kind::kError, title,
           "Project Zero is running and using these saves. Close the game first, then restore a save backup.", {"OK"},
           0, 0);
    return 0;
  }
  const std::vector<SaveBackups> saves = saves_with_backups();
  const std::string backups = shown(storage::to_utf8(storage::from_utf8(save_dir) / "backups"));
  if (saves.empty()) {
    for (;;) {
      const int b = ui.ask(Ui::Kind::kInfo, title,
                           "There are no save backups yet. The game keeps the last versions of every save "
                           "(backup_count in memcard.ini) in:\n" +
                               backups,
                           {"OK", "Saves Folder"}, 0, 0);
      if (b != 1) return 0;
      ui.open_folder(shown(save_dir));
    }
  }
  for (;;) {
    const int b = ui.ask(Ui::Kind::kInfo, title,
                         "This puts an earlier version of a save back from the backups in:\n" + backups +
                             "\n\nThe save that is on the card now is kept as a backup first, so nothing is lost. " +
                             std::to_string(saves.size()) + (saves.size() == 1 ? " save has" : " saves have") +
                             " backups; for each one you can choose a backup or go on to the next.",
                         {"Start", "Saves Folder", "Quit"}, 0, 2);
    if (b == 1) {
      ui.open_folder(shown(save_dir));
      continue;
    }
    if (b != 0) return 0;
    break;
  }
  int restored = 0;
  for (size_t i = 0; i < saves.size(); i++) {
    const SaveBackups& sb = saves[i];
    const std::string what = describe_file(sb.card_dir, sb.file);
    const SaveBackups now = backups_of(sb.card_dir, sb.file);  // up to date (an earlier choice may have changed it)
    size_t intact = 0;
    std::string newest;
    for (const SaveVersion& v : now.versions) {
      if (v.damaged) continue;
      if (intact++ == 0) newest = format_card_time(v.time);
    }
    const std::string when = format_card_time(now.time);
    std::string text =
        "Save " + std::to_string(i + 1) + " of " + std::to_string(saves.size()) + ": " + capitalized(what) + " on " +
        card_label(sb.slot, sb.card_dir) + "\n\nNow on the card: " +
        (now.present ? (when.empty() ? std::string("a version without a date") : "the version of " + when)
                     : std::string("nothing (the save was deleted)")) +
        "\nBackups: " + std::to_string(intact) + (newest.empty() ? std::string() : ", the newest of " + newest);
    const int b = ui.ask(Ui::Kind::kInfo, title, text, {"Choose a backup...", "Next save", "Quit"}, 1, 2);
    if (b == 0) {
      if (choose_backup(ui, sb.card_dir, sb.file, what))
        restored++;
      else
        i--;  // cancelled: this save again
      continue;
    }
    if (b != 1) break;
  }
  ui.ask(Ui::Kind::kInfo, title,
         restored == 0 ? std::string("No save was changed.")
                       : std::to_string(restored) + (restored == 1 ? " save was" : " saves were") +
                             " restored. Start the game to use " + (restored == 1 ? "it." : "them."),
         {"OK"}, 0, 0);
  log("card: restore of save backups: %d restored\n", restored);
  return restored;
}

std::string box_path(const std::string& path, const std::string& save_dir) {
  const std::vector<fs::path> p = parts_of(path), dir = parts_of(save_dir);
  // only a path below a save folder that has a name of its own (not a drive's root)
  if (dir.empty() || dir.back().has_root_path() || p.size() <= dir.size()) return path;
  for (size_t i = 0; i < dir.size(); i++)
    if (!same_part(p[i], dir[i])) return path;
  fs::path from_folder = p[dir.size() - 1];  // the save folder's own name, then the rest
  for (size_t i = dir.size(); i < p.size(); i++) from_folder /= p[i];
  return storage::to_utf8(from_folder.make_preferred());
}

std::string box_text(const std::string& text, const std::string& save_dir) {
  std::string out;
  for (size_t at = 0;;) {
    const size_t end = text.find('\n', at);
    out += box_path(text.substr(at, end == std::string::npos ? std::string::npos : end - at), save_dir);
    if (end == std::string::npos) return out;
    out += '\n';
    at = end + 1;
  }
}

}  // namespace fzgx::port::card::notice
