// Test-only: saves of F-Zero GX in the console's format (see save_import_console.h).
#include "save_import_console.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "card/card_internal.h"

extern "C" {
#include "main/archive.h"
#include "main/ranking.h"
#include "main/replay.h"
#include "main/spline.h"
}

namespace save_import_test {

namespace {

// `count` values of `size` bytes, `stride` apart, from `offset`.
struct Field {
  size_t offset, size, count, stride;
};

// The console's multi-byte values, from the console's offsets (the layouts of the game's files; nothing here comes
// from the converter or from the port's structures).
// The game data (MemcardSaveData) without its progress: the card's serial number in four parts, 12 controller
// configurations (four sets of three, 0x1C bytes each: four u16 then five u32), the save time (one u32), the race
// set-up (cup, cup course, course, the four players' machines).
std::vector<Field> game_fields() {
  std::vector<Field> f = {{0x0000, 2, 1, 0}, {0x0006, 2, 1, 0}, {0x01A0, 2, 1, 0}, {0x5520, 2, 1, 0},
                          {0x55C2, 4, 1, 0}, {0x55CA, 2, 3, 2}, {0x55D2, 2, 4, 0x20}};
  for (size_t k = 0; k < 4; k++) f.push_back({0x50 + 2 * k, 2, 12, 0x1C});
  for (size_t k = 0; k < 5; k++) f.push_back({0x58 + 4 * k, 4, 12, 0x1C});
  return f;
}

// The game progress (offsets inside it): nine u64 bit sets, the key, the story (three difficulties of 0x30 bytes:
// four u16, then ten best times of four bytes whose last two are a u16), a u32, 48 records of 0x180 bytes (11 entries
// of 0x20 bytes: u32 time, u32 lap, u16 speed at +0x18; a u16 at +0x160), five u32 from tickets on, the 41 u16
// interview flags.
std::vector<Field> progress_fields() {
  std::vector<Field> f = {{0x00, 8, 6, 8}, {0x48, 8, 3, 8}, {0x60, 4, 1, 0}, {0xF4, 4, 1, 0},
                          {0x48F8, 4, 1, 0}, {0x4900, 4, 2, 4}, {0x4910, 4, 2, 4}, {0x4B66, 2, 41, 2}};
  for (size_t d = 0; d < 3; d++) {
    f.push_back({0x64 + 0x30 * d, 2, 4, 2});
    f.push_back({0x64 + 0x30 * d + 0x0A, 2, 10, 4});
  }
  for (size_t r = 0; r < 48; r++) {
    const size_t rec = 0xF8 + 0x180 * r;
    f.push_back({rec + 0x00, 4, 11, 0x20});
    f.push_back({rec + 0x04, 4, 11, 0x20});
    f.push_back({rec + 0x18, 2, 11, 0x20});
    f.push_back({rec + 0x160, 2, 1, 0});
  }
  return f;
}

// A ghost: the record (u16 frames 0x18, u32 0x1C, f32 0x20, u16 milliseconds 0x26), 1000 frames of 0x10 bytes from
// 0x28 (u16 +4, u16 +6, two u32 +8 +0xC).
std::vector<Field> ghost_fields() {
  return {{0x18, 2, 1, 0},    {0x1C, 4, 2, 4},     {0x26, 2, 1, 0},     {0x28 + 4, 2, 1000, 0x10},
          {0x28 + 6, 2, 1000, 0x10}, {0x28 + 8, 4, 1000, 0x10}, {0x28 + 0xC, 4, 1000, 0x10}};
}

void swap_fields(uint8_t* base, size_t room, const std::vector<Field>& fields) {
  for (const Field& f : fields)
    for (size_t i = 0; i < f.count; i++) {
      uint8_t* p = base + f.offset + i * f.stride;
      if (f.offset + i * f.stride + f.size > room) continue;
      for (size_t a = 0, b = f.size - 1; a < b; a++, b--) std::swap(p[a], p[b]);
    }
}

uint32_t get32_host(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
uint32_t get32_be(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (p[2] << 8) | p[3]; }

uint16_t data_crc(const std::vector<uint8_t>& gci) {
  return crc16_calc(gci.data() + kEntry + 2, static_cast<s32>(gci.size() - kEntry - 2));
}

}  // namespace

size_t payload_size(int kind, size_t replay_size) {
  switch (kind) {
    case kGame: return 0x59E0;
    case kGhost: return 0x3EA8;
    case kGarage: return 4 * sizeof(CustomMachine);
    case kEmblem: return 0x2000;
    default: return replay_size;
  }
}

size_t blocks_for(size_t payload) { return (kHeader + payload + kBlock - 1) / kBlock; }

std::string file_name(int kind, uint32_t seed, size_t payload) {
  char name[40];
  switch (kind) {
    case kGame: return "f_zero.dat";
    case kGarage: return "fzc.dat";
    case kGhost:
      std::snprintf(name, sizeof name, "fzg%08X%08X.dat", 0x0123ABCDu + seed, 0x89EF4567u ^ seed);
      return name;
    case kEmblem:
      std::snprintf(name, sizeof name, "fze%05X%05X%06X%08X.dat", unsigned(payload), unsigned(payload),
                    0x00A1B2u + seed, 0x2F00F00Du + seed);
      return name;
    default:
      std::snprintf(name, sizeof name, "fzr%08X%05X%08X.dat", unsigned(payload), 0x1F00u + seed, 0x2F00BEEFu + seed);
      return name;
  }
}

std::vector<uint8_t> make_plain(int kind, uint32_t seed, size_t payload) {
  std::vector<uint8_t> p(payload);
  uint32_t x = 0x9E3779B9u ^ (seed * 0x85EBCA6Bu) ^ (uint32_t(kind) << 24);
  for (uint8_t& b : p) {
    x = x * 1664525u + 1013904223u;
    b = static_cast<uint8_t>((x >> 24) | 1);  // never zero
  }
  return p;
}

void progress_crypt(uint8_t* progress, uint32_t key) {
  uint32_t seed = key ^ 0xCAE87FB5u;
  for (size_t i = 0; i < sizeof(GameProgress); i++) {
    if (i >= 0x60 && i < 0x64) continue;  // the key's bytes take no random number
    seed = seed * 0x676A4B6Bu + 0x33CBu;
    progress[i] ^= static_cast<uint8_t>(((seed >> 16) & 0x7FFF) % 255 + 1);
  }
}

std::vector<uint8_t> console_payload(int kind, const std::vector<uint8_t>& plain) {
  std::vector<uint8_t> c = plain;
  switch (kind) {
    case kGame: {
      uint8_t* progress = c.data() + kProgress;
      const uint32_t key = get32_host(progress + 0x60);
      swap_fields(c.data(), c.size(), game_fields());
      swap_fields(progress, sizeof(GameProgress), progress_fields());
      progress_crypt(progress, key);
      break;
    }
    case kGhost: swap_fields(c.data(), c.size(), ghost_fields()); break;
    case kGarage: {
      std::vector<uint8_t> stream(sizeof(CustomMachine) + 16);
      for (size_t m = 0; m < 4; m++) {
        CustomMachine machine;
        std::memcpy(&machine, plain.data() + m * sizeof(CustomMachine), sizeof machine);
        std::fill(stream.begin(), stream.end(), 0);
        u32 pos = 0;
        replay_bits_write_custom_machine(stream.data(), &pos, &machine, static_cast<u32>(stream.size()));
        pos = 0;
        for (size_t i = 0; i < sizeof(CustomMachine); i++)
          c[m * sizeof(CustomMachine) + i] = static_cast<uint8_t>(replay_bits_read(stream.data(), &pos, 8));
      }
      break;
    }
    default: break;  // emblems, replays: bytes on both machines
  }
  return c;
}

std::vector<uint8_t> native_payload(int kind, const std::vector<uint8_t>& plain) {
  std::vector<uint8_t> n = plain;
  if (kind == kGame) progress_crypt(n.data() + kProgress, get32_host(n.data() + kProgress + 0x60));
  return n;
}

std::vector<uint8_t> plain_of_native(int kind, const std::vector<uint8_t>& native) {
  std::vector<uint8_t> p = native;
  if (kind == kGame) progress_crypt(p.data() + kProgress, get32_host(p.data() + kProgress + 0x60));
  return p;
}

std::vector<uint8_t> plain_of_console(int kind, const std::vector<uint8_t>& console) {
  std::vector<uint8_t> p = console;
  switch (kind) {
    case kGame: {
      uint8_t* progress = p.data() + kProgress;
      progress_crypt(progress, get32_be(progress + 0x60));
      swap_fields(progress, sizeof(GameProgress), progress_fields());
      swap_fields(p.data(), p.size(), game_fields());
      break;
    }
    case kGhost: swap_fields(p.data(), p.size(), ghost_fields()); break;
    case kGarage: {
      std::vector<uint8_t> stream(sizeof(CustomMachine) + 16);
      for (size_t m = 0; m < 4; m++) {
        std::fill(stream.begin(), stream.end(), 0);
        u32 pos = 0;
        for (size_t i = 0; i < sizeof(CustomMachine); i++)
          replay_bits_write(stream.data(), &pos, console[m * sizeof(CustomMachine) + i], 8,
                            static_cast<u32>(stream.size()));
        CustomMachine machine;
        pos = 0;
        replay_bits_read_custom_machine(stream.data(), &pos, &machine);
        std::memcpy(p.data() + m * sizeof(CustomMachine), &machine, sizeof machine);
      }
      break;
    }
    default: break;
  }
  return p;
}

uint8_t version_of(int kind) { return kind == kGame ? 0x0B : kind == kReplay ? 0x04 : 0x01; }

void set_checksum(std::vector<uint8_t>& gci, bool big_endian) {
  const uint16_t crc = data_crc(gci);
  if (big_endian) {
    gci[kEntry] = static_cast<uint8_t>(crc >> 8);
    gci[kEntry + 1] = static_cast<uint8_t>(crc);
  } else {
    std::memcpy(&gci[kEntry], &crc, 2);
  }
}

std::vector<uint8_t> gci_file(int kind, const char game[4], const std::string& name, uint8_t version,
                              const std::vector<uint8_t>& payload, bool big_endian, int checksum_bytes,
                              uint32_t time) {
  const size_t blocks = blocks_for(payload.size());
  std::vector<uint8_t> f(kEntry + blocks * kBlock, 0);
  fzgx::port::card::DirEntry e;
  std::memcpy(e.gameName, game, 4);
  std::memcpy(e.company, "8P", 2);
  e.bannerFormat = 2;
  std::memcpy(e.fileName, name.data(), std::min(name.size(), sizeof e.fileName));
  e.time = time;
  e.iconAddr = 0x60;
  e.iconFormat = 2;
  e.iconSpeed = 3;
  e.permission = 4;
  e.startBlock = 5;
  e.length = static_cast<u16>(blocks);
  e.commentAddr = 4;
  fzgx::port::card::encode_header(e, f.data());
  uint8_t* h = f.data() + kEntry;
  h[2] = static_cast<uint8_t>(kind);
  h[3] = version;
  std::memcpy(h + 4, "F-ZERO GX", 9);
  std::memcpy(h + 0x24, "test save", 9);
  for (size_t i = 0x60; i < kHeader; i++) h[i] = static_cast<uint8_t>(i * 13 + 7);  // banner and icon
  std::memcpy(h + kHeader, payload.data(), payload.size());
  // the two last bytes of the file (padding: the game data, ghosts, garage, emblems and the replays here have some)
  uint8_t* pad = f.data() + f.size() - 2;
  for (uint32_t v = 0; v < 0x10000; v++) {
    pad[0] = static_cast<uint8_t>(v >> 8);
    pad[1] = static_cast<uint8_t>(v);
    set_checksum(f, big_endian);
    const bool same = f[kEntry] == f[kEntry + 1];
    if (checksum_bytes < 0 || same == (checksum_bytes == 1)) break;
  }
  return f;
}

std::vector<uint8_t> payload_of(const std::vector<uint8_t>& gci, size_t payload) {
  if (gci.size() < kEntry + kHeader + payload) return {};
  return std::vector<uint8_t>(gci.begin() + kEntry + kHeader, gci.begin() + kEntry + kHeader + payload);
}

std::string unlocks_line(const uint8_t* plain_progress) {
  GameProgress g;
  std::memcpy(&g, plain_progress, sizeof g);
  const GameProgressExtra* extra = &g.extra;
  unsigned long long movies = 0;
  char staff[sizeof(g.staff_ghost_flags) * 2 + 1];
  for (u32 i = 0; i < MAIN_PILOT_NUM; i++)
    if (extra->ending_movie[i] != 0) movies |= 1ull << i;
  for (u32 i = 0; i < sizeof(g.staff_ghost_flags); i++)
    std::snprintf(&staff[i * 2], 3, "%02x", unsigned(g.staff_ghost_flags[i]));
  char line[1024];
  std::snprintf(line, sizeof line,
                "unlocks: cups %02x %02x %02x %02x diamond %u master %u | story unlocked %04x %04x %04x cleared %04x "
                "%04x %04x available %04x new %04x | movies %011llx | staff %s | parts avail %016llx %016llx | pilots "
                "avail %016llx | ax %08x ax_avail %08x | rewards %08x | tickets %u",
                unsigned(extra->cups_cleared[0]), unsigned(extra->cups_cleared[1]), unsigned(extra->cups_cleared[2]),
                unsigned(extra->cups_cleared[3]), unsigned(extra->diamond_cup), unsigned(extra->master_class),
                unsigned(g.story[0].chapters_unlocked), unsigned(g.story[1].chapters_unlocked),
                unsigned(g.story[2].chapters_unlocked), unsigned(g.story[0].chapters_cleared),
                unsigned(g.story[1].chapters_cleared), unsigned(g.story[2].chapters_cleared),
                unsigned(g.story[0].chapters_available), unsigned(g.story[0].chapters_new), movies, staff,
                static_cast<unsigned long long>(g.parts_available[0]),
                static_cast<unsigned long long>(g.parts_available[1]),
                static_cast<unsigned long long>(g.pilots_available), unsigned(g.ax_courses),
                unsigned(g.ax_courses_available), unsigned(g.reward_flags), unsigned(g.tickets));
  return line;
}

}  // namespace save_import_test
