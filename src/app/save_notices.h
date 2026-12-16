// Saves in the application: the game's check and words for the card layer, the crash mark, and the damaged-save
// notices as SDL message boxes (docs/INPUT_AND_SAVES.md "Damaged saves: what the player sees").
#pragma once

#include <string>
#include <vector>

struct SDL_Window;

namespace fzgx::app {

// After port::init: installs the game's check of its files and its words for them, refuses to start when another
// program uses the save folder (returns false: the caller ends), then the crash mark (card::begin_session; after a
// crash the saves are checked at once) and the notices: with `dialogs` (a player at the screen: not headless, no
// scripted input or frame limit) a message box per damaged save, before the game starts for those found now and inside
// the game's mount for those found later; without, they are only logged. `window` = the parent of the messages.
bool saves_begin(SDL_Window* window, bool dialogs);

// ProjectZero --restore-saves: restores save backups by choice (card::notice::restore_walk), without starting the game.
// Returns the process exit code.
int run_restore_saves(const std::string& data_dir, const std::string& save_dir);

// ProjectZero --import-save FILE...: imports the GameCube / Dolphin saves `files` (.gci, UTF-8 paths) onto the memory
// card in Slot A (experimental; import_saves in save_import_walk.h: one question when a save of the card would be
// replaced, one message with the result), without starting the game. As --restore-saves, the check after a crash of
// the game comes first. Returns the process exit code: 0 every file imported (or on the card already), 1 some refused
// and the others imported, 3 nothing imported.
int run_import_saves(const std::string& data_dir, const std::string& save_dir, const std::vector<std::string>& files);

}  // namespace fzgx::app
