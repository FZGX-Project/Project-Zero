// Test-only: saves of F-Zero GX in the console's format (a GameCube's or Dolphin's .gci files), made from the port's
// structures, for the tests of the save import (src/app/save_import.h). The console's byte order is written here
// field by field from the console's offsets (docs/INPUT_AND_SAVES.md "Byte order", the layouts of the game's files),
// independently of the converter's tables; the garage through the game's own replay writer (replay.c
// replay_bits_write_custom_machine: the console's byte image of a custom machine). Never used by the program.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace save_import_test {

// The kinds of file (memcard.h MEMCARD_FILE_*).
enum Kind { kGame = 1, kGhost = 2, kGarage = 3, kEmblem = 4, kReplay = 5 };

constexpr size_t kEntry = 64;       // the GCI directory entry
constexpr size_t kBlock = 8192;     // a card block
constexpr size_t kHeader = 0x2060;  // MemcardFileHeader
constexpr size_t kProgress = 0x1C0; // the game progress in the game data (MemcardSaveData)

// The payload size of a kind (emblems: an image, replays: a stream of `replay_size` bytes).
size_t payload_size(int kind, size_t replay_size = 0x3F80);
// The file's blocks for a payload.
size_t blocks_for(size_t payload);
// A file name of the kind as the game makes it ("f_zero.dat", "fzg<16 hex>.dat", ...; emblems and replays carry the
// payload's size), `seed` varies the time stamp part.
std::string file_name(int kind, uint32_t seed, size_t payload);
// A payload of the kind in the port's byte order with distinct non-zero values from `seed` in every byte; "plain": the
// game data's progress is not encrypted (its key is the u32 at progress + 0x60).
std::vector<uint8_t> make_plain(int kind, uint32_t seed, size_t payload);

// The progress encryption (spline.c progress_encrypt / progress_decrypt): the same loop both ways.
void progress_crypt(uint8_t* progress, uint32_t key);

// The console's payload (big-endian) of the plain payload: every multi-byte field swapped from the console offsets,
// the game data's progress encrypted with its key (stored big-endian), the garage through the game's replay writer.
std::vector<uint8_t> console_payload(int kind, const std::vector<uint8_t>& plain);
// The port's payload of the plain payload: the game data's progress encrypted with its key (stored in host order).
std::vector<uint8_t> native_payload(int kind, const std::vector<uint8_t>& plain);
// The plain payload of a payload in the port's byte order (the game data's progress decrypted).
std::vector<uint8_t> plain_of_native(int kind, const std::vector<uint8_t>& native);
// The plain payload of a payload in the console's byte order (decrypted and swapped back: for `export`'s round trip).
std::vector<uint8_t> plain_of_console(int kind, const std::vector<uint8_t>& console);

// A whole .gci file: the entry (game code `game`, maker "8P", the file name), the header (type `kind`, `version`, the
// comments, banner bytes), the payload, padding to whole blocks, the checksum in big-endian (`big_endian`) or host
// order. `checksum_bytes`: 1 the two checksum bytes are made equal (a checksum that reads the same in both orders, by
// changing two padding bytes), 0 they are made different, -1 as they come.
std::vector<uint8_t> gci_file(int kind, const char game[4], const std::string& name, uint8_t version,
                              const std::vector<uint8_t>& payload, bool big_endian, int checksum_bytes = 0,
                              uint32_t time = 0x2F000000u);
// The header version the game writes for a kind (0x0B, 1, 1, 1, 4).
uint8_t version_of(int kind);
// Stores the file's checksum (crc16_calc over data[2..]) anew in big-endian or host order.
void set_checksum(std::vector<uint8_t>& gci, bool big_endian);
// The payload of a .gci file (after the entry and the header; padding left out: `payload` bytes).
std::vector<uint8_t> payload_of(const std::vector<uint8_t>& gci, size_t payload);

// The "!unlocks" line of the development commands (src/app/dev_commands.c dev_print_unlocks) for a plain progress.
std::string unlocks_line(const uint8_t* plain_progress);

}  // namespace save_import_test
