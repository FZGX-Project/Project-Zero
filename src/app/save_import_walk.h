// Importing saves of a GameCube or Dolphin onto the memory card in Slot A (experimental; docs/INPUT_AND_SAVES.md
// "Importing GameCube / Dolphin saves"): the player's questions and answers around the converter (save_import.h) and
// the card layer (src/port/card card_internal.h card_serial, import_file). No SDL: the messages go through a
// card::notice::Ui (the app: message boxes; tests: a script).
#pragma once

#include <string>
#include <vector>

#include "card/notice.h"

namespace fzgx::app {

// Imports the console .gci files `files` (UTF-8 paths) onto the card in Slot A of the save folder `save_dir` (memcard.ini;
// port::init must have been called with this save folder). Refused at once (one message) while the game runs on these
// saves or when Slot A has no card. Each file is read and identified; when one would replace a save of the card (the
// game data, the garage, a save with the same name and other contents) one message asks first [Import] [Cancel]; the
// files there now are kept as backups. A new card folder becomes a card first. One message lists the result, and every
// file gets a line on the standard output ("import: <file>: imported as <host file> (added|replaced|already there)",
// "import: <file>: refused: <reason>"). Returns 0 when every file was imported (or was there already), 1 when some were
// refused and the others imported, 3 when nothing was imported (refused, cancelled, the game running, no card).
int import_saves(port::card::notice::Ui& ui, const std::string& save_dir, const std::vector<std::string>& files);

}  // namespace fzgx::app
