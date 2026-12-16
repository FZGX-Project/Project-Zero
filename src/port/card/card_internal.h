// Memory-card layer internals: the GCI file format, slot control for a settings UI, test hooks.
// See docs/INPUT_AND_SAVES.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "dolphin/card.h"

namespace fzgx::port::card {

// ---- GCI files ---------------------------------------------------------------------------------
// A .gci file is the file's 64-byte directory entry (big-endian, the console's on-card layout)
// followed by length * CARD_SECTOR_SIZE bytes of data. The header is authoritative; the host file
// name is only a handle.
constexpr size_t kGciHeaderSize = 64;

struct DirEntry {
  u8 gameName[4] = {0xFF, 0xFF, 0xFF, 0xFF};  // 0x00
  u8 company[2] = {0xFF, 0xFF};               // 0x04
  u8 pad0 = 0xFF;                             // 0x06
  u8 bannerFormat = 0;                        // 0x07
  char fileName[CARD_FILENAME_MAX] = {};      // 0x08 not NUL-terminated at 32 characters
  u32 time = 0;                               // 0x28 seconds since 2000-01-01 (local time)
  u32 iconAddr = 0xFFFFFFFFu;                 // 0x2C
  u16 iconFormat = 0;                         // 0x30
  u16 iconSpeed = 0;                          // 0x32
  u8 permission = 0;                          // 0x34 CARD_ATTR_*
  u8 copyTimes = 0;                           // 0x35
  u16 startBlock = 0;                         // 0x36 first block on the card (informational natively)
  u16 length = 0;                             // 0x38 size in blocks
  u16 pad1 = 0xFFFF;                          // 0x3A
  u32 commentAddr = 0xFFFFFFFFu;              // 0x3C
};

void encode_header(const DirEntry& e, uint8_t out[kGciHeaderSize]);
DirEntry decode_header(const uint8_t in[kGciHeaderSize]);

// Host file name for a directory entry: "<company>-<game>-<file name>.gci" with characters that
// are unsafe in file names replaced by '_' (e.g. "8P-GFZE-fzgx_save.gci").
std::string host_file_name(const DirEntry& e);

// Blocks available for files on a card of `size_mbit` megabits (5 system blocks are reserved):
// 4 -> 59, 8 -> 123, 16 -> 251, 32 -> 507, 64 -> 1019, 128 -> 2043.
int user_blocks(int size_mbit);

// CARDStat offsets of banner, icons, palettes and data from the entry's formats (the console's
// rule). An entry without icons (iconAddr 0xFFFFFFFF) gets its formats and speeds cleared.
void compute_icon_offsets(DirEntry& e, CARDStat* stat);

// ---- slots ---------------------------------------------------------------------------------------
// Inserts the card folder `folder` (absolute, or relative to the save folder) into slot `chan`, or
// empties the slot ("" or "none"). A mounted card is unmounted first; the game's detach callback
// runs at the next safe point with CARD_RESULT_NOCARD, like pulling the card out of the console.
// The change lasts until CARDInit reads memcard.ini again.
void set_slot_folder(s32 chan, const std::string& folder);
std::string slot_folder(s32 chan);  // UTF-8 path of the inserted card folder, "" if empty

// memcard.ini for a settings UI (docs/INPUT_AND_SAVES.md "memcard.ini"; the launcher's Saves page). CARDInit reads the
// file (and writes these defaults when it is missing); a change takes effect at the next CARDInit, or at once through
// set_slot_folder() / backup::set_count().
struct SlotSettings {
  std::string slot[CARD_NUM_CHANS] = {"card_a", "card_b"};  // folder: relative to the save folder or absolute; "none"
  int new_card_size_mbit = 16;                              // 4, 8, 16, 32, 64 or 128
  int backup_count = 3;                                     // 0..backup::kMaxCount
};
// Reads <save_dir>/memcard.ini into `s` (false if it cannot be read: `s` unchanged); values out of range are ignored.
bool load_slot_settings(const std::string& save_dir, SlotSettings& s);
// Writes <save_dir>/memcard.ini (crash-safe, with its explanations); values out of range are written as the defaults.
bool save_slot_settings(const std::string& save_dir, const SlotSettings& s);
// memcard.ini's text as save_slot_settings writes it.
std::string slot_settings_text(const SlotSettings& s);

// ---- backups, damage checks, crash recovery (docs/INPUT_AND_SAVES.md "Backups and recovery") -----------------
// The game's own check of a save's contents. The card layer knows only the GCI format; the game side installs this
// hook (the app: src/app/save_check.c) so that the card layer can tell a damaged save from an intact one.
// `entry` = the file's directory entry (already checked: consistent with the file size), `data` = its
// entry.length * CARD_SECTOR_SIZE bytes. Called on the game context and at start-up, never concurrently.
enum class SaveCheck {
  kValid,        // the game's check passes
  kDamaged,      // the game would reject it as damaged (e.g. its checksum does not match)
  kUnknown,      // not a file the game checks (another game's file, a temporary file of the game)
  kConsoleFile,  // a save made by a GameCube or Dolphin (the console's byte order): the game cannot read it as it is,
                 // so the card layer treats it as damaged; the player imports it instead (src/app/save_import.h)
};
using SaveCheckFn = SaveCheck (*)(const DirEntry& entry, const uint8_t* data, size_t size);
void set_save_check(SaveCheckFn check);  // nullptr: only the GCI structure is checked

// Crash detection. begin_session() puts the mark <save_dir>/session.lock and registers end_session() to run at a
// normal exit (std::exit or returning from main), which removes it after the pending saves landed. If the mark of
// an earlier run is still there, that run crashed or was killed: every save of the card folders of memcard.ini is
// checked and repaired at once (as at every mount), and true is returned. Call after init() and set_save_check(),
// before the game starts.
bool begin_session();
void end_session();

// What the recovery did in this run (one line per restored, finished or unrepairable file), oldest first; also
// logged and appended to <save_dir>/backups/recovery.log.
std::vector<std::string> recovery_messages();

// ---- damaged saves: notices for the player, restoring a backup by choice (docs/INPUT_AND_SAVES.md "Damaged
// saves: what the player sees"; the dialogs are in notice.h) ------------------------------------------------------
// What the recovery found: one event per damaged file (a file that stays damaged is reported once per run and
// content). Interrupted saves that were finished are no damage and make no event.
struct RecoveryEvent {
  enum class Kind {
    kRestored,     // replaced by its newest intact backup
    kNotRepaired,  // damaged, and it has no intact backup
  };
  Kind kind = Kind::kRestored;
  bool at_start = false;     // found by the check after a crash (begin_session); else when the game mounted the card
  int slot = -1;             // 0 = memory card A, 1 = B
  std::string card_dir;      // the card folder (UTF-8)
  std::string backup_dir;    // its backup store, backups/<card folder> (UTF-8)
  std::string file;          // host file name in the card folder; "card.ini" = the card's own settings
  std::string why;           // what is wrong with it
  std::string kept_as;       // where the damaged file is (or, with card_broken, will be) kept (UTF-8 path); "" none
  std::string backup;        // kRestored: the version file it was restored from (UTF-8 path)
  uint32_t backup_time = 0;  // kRestored: when the game wrote that version (GCI time stamp), 0 = unknown
  bool card_broken = false;  // kNotRepaired: its GCI structure is broken, or it is card.ini: the mount reports the
                             // whole card as damaged; the game's CARDCheck then sets the file aside as kept_as
                             // (card.ini: writes a new one)
  bool console_file = false;  // it is a save of a GameCube or Dolphin (SaveCheck::kConsoleFile), moved aside as
                              // kept_as (kNotRepaired: the game does not see it, so it offers no deletion)
};
std::vector<RecoveryEvent> take_recovery_events();  // the events since the last call, oldest first

// Called on the game context inside a mount (CARDMount, CARDMountAsync) right after the recovery made new events and
// before the mount reads the card folder: the app shows the notices there (the game waits for its mount meanwhile),
// and a backup the player restores (restore_version) is what the game then reads. nullptr: no hook.
void set_recovery_hook(void (*hook)());

// The player's words for a save ("your game data", "the ghost of ..."): the game side installs this (the app:
// src/app/save_check.c); the card layer knows no game. `data`/`size` = the save's data (may be damaged; nullptr/0
// when only the directory entry is known). "" = no words for it.
using DescribeFn = std::string (*)(const DirEntry& entry, const uint8_t* data, size_t size);
void set_save_describer(DescribeFn describe);
// Words for the file `file` (host name) of card folder `card_dir`: from the file if its directory entry is readable,
// else from its newest backup, else from its name; "the memory card's own settings (card.ini)" for card.ini.
std::string describe_file(const std::string& card_dir, const std::string& file);
// "memory card A" / "memory card B" / "the memory card in <folder>".
std::string card_label(int slot, const std::string& card_dir);
// A GCI time stamp (seconds since 2000-01-01 local time) as "2026-10-27 14:03"; "" for 0.
std::string format_card_time(uint32_t t);

struct SaveVersion {
  std::string path;      // the version file (UTF-8)
  uint32_t time = 0;     // when the game wrote it (GCI time stamp), 0 = unknown
  uint64_t size = 0;     // bytes
  bool damaged = false;  // fails the checks: cannot be restored
  bool current = false;  // the save in the card folder has the same data now
};
struct SaveBackups {
  int slot = -1;
  std::string card_dir, backup_dir, file;  // UTF-8; file = host file name
  bool present = false;                    // the save is in the card folder now
  uint32_t time = 0;                       // ... its time stamp
  std::vector<SaveVersion> versions;       // newest first
};
// The saves (.gci) of the card folders in the slots that have backups, deleted saves included; by slot, then name.
std::vector<SaveBackups> saves_with_backups();
SaveBackups backups_of(const std::string& card_dir, const std::string& file);
// Makes the version file `version` the save `file` of card folder `card_dir` again. The file there now is kept first
// (as the newest backup; a damaged one as *.bad), so nothing is lost; no version is rotated out by this. Refused
// (false, `error` in the player's words) while the game has that card mounted (except inside the recovery hook of
// its mount), for a damaged version, or when the save would not fit on the card.
bool restore_version(const std::string& card_dir, const std::string& file, const std::string& version,
                     std::string& error);

// ---- importing saves of a GameCube or Dolphin (docs/INPUT_AND_SAVES.md "Importing GameCube / Dolphin saves"; the
// conversion and the player's questions are the app's: src/app/save_import.h, save_import_walk.h) ---------------------
// The serial number of the card in folder `card_dir` (card.ini): the game data holds it, and the game refuses game data
// of another card. A serial number card.ini holds is kept, also when the rest of card.ini is incomplete (a mount and the
// game's check keep it too). With `create`, a folder without one becomes a card first: card.ini with a new serial
// number, the encoding and size of card.ini or those of a new card (memcard.ini's new_card_size_mbit), its saves listed
// by the next mount; a card.ini that is there is kept first (an intact one as a backup, else as card.ini.bad). Without
// `create` nothing is written (serial 0 when there is none). Refused (false, `error` in the player's words) while the
// game has the card mounted, or when card.ini cannot be written.
bool card_serial(const std::string& card_dir, uint64_t& serial, std::string& error, bool create = true);
// The save of card folder `card_dir` whose directory entry has the same directory name (game code, maker code and file
// name) as the whole .gci file `gci`: its host file name, its bytes in `bytes`; "" when the card has none.
std::string card_file_like(const std::string& card_dir, const std::vector<uint8_t>& gci, std::vector<uint8_t>& bytes);
enum class ImportOutcome {
  kAdded,     // a new file of the card
  kReplaced,  // it replaced the card's file with its directory name (kept first as the newest backup)
  kSame,      // the card's file with its directory name has the same data already: nothing written
};
// Puts the whole .gci file `gci` (already converted: src/app/save_import.h) on the card in folder `card_dir`: under the
// host name of the card's file with its directory name, else a new one (`host`). The file there now is kept first as
// the newest backup (a damaged one as *.bad), so "Restore an earlier version..." puts it back. Refused (false, `error`
// in the player's words, nothing written) while the game has that card mounted, when `gci` is no consistent GCI file,
// or when the card would hold more blocks than it has or more than 127 files. A line in backups/recovery.log.
bool import_file(const std::string& card_dir, const std::vector<uint8_t>& gci, ImportOutcome& outcome,
                 std::string& host, std::string& error);

// Another program (the game, or fzgx --restore-saves) runs on this save folder now: it holds the session mark
// (an operating-system lock on session.lock, released when that program ends in any way). begin_session() neither
// takes over its mark nor checks the saves then.
bool session_running_elsewhere();

// Forgets all state (CARDInit starts over). For tests.
void shutdown();

// Diagnostics (the session log, docs/DIAGNOSTICS.md): `fn` hears of every card operation of the game with its final
// result (an asynchronous one when its result reaches the game): `op` "mount", "unmount", "check", "format", "open",
// "create", "read", "write", "delete" or "rename", the card file ("" for operations on the whole card; "old -> new"
// for a rename), the bytes asked for (read, write, create) and the CARD_RESULT_* code. Queries (probe, status,
// attributes, free blocks) and closing a file are not reported. nullptr: none.
using OpObserver = void (*)(const char* op, int chan, const char* file, int bytes, int result);
void set_op_observer(OpObserver fn);

}  // namespace fzgx::port::card
