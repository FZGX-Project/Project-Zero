// Damaged-save notices and restoring a save backup by choice: what the player is told and asked (docs/
// INPUT_AND_SAVES.md "Damaged saves: what the player sees"). The decisions live here, the dialogs behind a small
// interface: the app shows them as SDL message boxes (src/app/save_notices.cpp), tests answer them from a script.
// The words for a save come from the game side (card::set_save_describer); this module knows no game.
#pragma once

#include <string>
#include <vector>

namespace fzgx::port::card::notice {

class Ui {
 public:
  enum class Kind { kInfo, kWarning, kError };
  virtual ~Ui() = default;
  // Shows `text` with `buttons` (left to right) and waits for the player: returns the index of the button chosen;
  // `default_button` is chosen by Enter, `cancel_button` by Escape and by closing the message.
  virtual int ask(Kind kind, const std::string& title, const std::string& text, const std::vector<std::string>& buttons,
                  int default_button, int cancel_button) = 0;
  // Opens `path` (a folder) in the system's file manager.
  virtual void open_folder(const std::string& path) = 0;
};

// Shows the recovery events made since the last call (card::take_recovery_events), one message each, with the buttons
// [OK] [Choose another backup...] [Saves Folder] (the middle one only when the save has another intact backup).
// Returns the number of events shown.
int show_recovery_events(Ui& ui);

// Lets the player choose one of the intact backups of the save `file` (host file name) of card folder `card_dir`,
// newest first with date, time and size, and restores it (card::restore_version: the file there now is kept as a
// backup first). `what` = the save in the player's words (card::describe_file). Returns true if one was restored.
bool choose_backup(Ui& ui, const std::string& card_dir, const std::string& file, const std::string& what);

// fzgx --restore-saves: walks through the saves that have backups (card::saves_with_backups; deleted saves too) and
// asks for each whether to restore one. Refuses while the game runs on these saves (card::session_running_elsewhere).
// `save_dir` = the save folder (UTF-8, for the [Saves Folder] button). Returns the number of saves restored.
int restore_walk(Ui& ui, const std::string& save_dir);

// A path as a message box shows it: a path inside the save folder `save_dir` relative to the save folder's parent, so
// that it starts with the save folder's own name ("save\backups\card_a" for C:\Games\ProjectZero\save\backups\card_a);
// the save folder itself, a path outside it and a text that is no path come back unchanged. / and \ are the same
// separator, and on Windows letters count in any case (C: and c: are one drive); the result has the system's
// separators. Pure: the file system is not asked. The texts above keep the full paths (the session log prints them
// so); a message box shows them through box_text, so that a task dialog does not shorten a long path in its middle.
std::string box_path(const std::string& path, const std::string& save_dir);

// `text` as a message box shows it: each line that is a path is given as box_path gives it (every path in the texts
// above is a line of its own).
std::string box_text(const std::string& text, const std::string& save_dir);

}  // namespace fzgx::port::card::notice
