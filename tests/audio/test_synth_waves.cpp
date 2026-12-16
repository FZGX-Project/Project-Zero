// No sound of F-Zero GX plays the sound driver's synthesized waves (ctest audio_synth_waves_unused; docs/AUDIO.md
// "sasnd"). 0.5.0 loads the waves' real bytes from the user's main.dol (src/app/dol_assets.h); this data test shows why
// nothing becomes audible, so the vk_guard sound of every scenario must stay as it was.
//
// The sasnd driver (src/game/dol/sasnd*.c) keys a voice on in two ways only: a note-on message (status 0x9N with a
// velocity, or 0xDN in a direct sequence) keys every layer of the program of each channel mapped to slot N of the
// message's part (sasnd_channel_message 0x9000), and a sound-effect slot plays the tracks of a sound effect
// (sasnd_se.c). A tone or track whose wave id is 1..0xFF plays a synthesized wave (sasnd_key_on). Over the four banks
// snd/normal_se/PACK0-3.bin this test walks:
//   - every tone of every program of every program bank (key split and direct-index layers: tones 0..count, the key
//     split's "past the last one" included; drum maps: one tone per key), the bank's fixed program (TBLD +0x28: the
//     program of every SASND_CH_FIXED_PROGRAM channel, whatever bank or program it selects) and every track of every
//     sound effect: the only one naming a synthesized wave is program bank 0 / program 0 / layer 0 / tone 0 (wave 1, a
//     sine), in each bank;
//   - the channel descriptors of the SE arrangement (all of them SASND_CH_FIXED_PROGRAM: they play the fixed program)
//     and of the songs (the channels without SASND_CH_FIXED_PROGRAM, the only ones that can play program 0: song 0's
//     slot 0);
//   - every sequence (list sequences with their list entries, jumps and posted commands, direct sequences with their
//     0xD0 notes; running status kept across a track's event blocks as sasnd_seq_update does): every note-on is on a
//     slot of its bank's SE arrangement whose channels have SASND_CH_FIXED_PROGRAM, and none on a slot of a song
//     channel without it, in any bank.
// So program 0's tone never sounds. What the game itself posts to the driver (sequence starts A8xx / A9xx, sound-effect
// slot commands and control changes, no note-ons: main.rel sound.c) is from reading its code, not checked here.
// Needs FZGX_DATA (exit code 77 = skipped without it). Prints counts only, never disc bytes.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "gcax_bank.h"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                                                 \
    }                                                                               \
  } while (0)

// The bank data (TBLD) with bounds-checked reads: a read outside it marks the bank as not understood.
struct Tbld {
  const uint8_t* p = nullptr;
  size_t n = 0;
  bool bad = false;
  uint8_t u8(size_t o) {
    if (o >= n) return bad = true, 0;
    return p[o];
  }
  uint16_t u16(size_t o) {
    if (o + 2 > n) return bad = true, 0;
    return gcax::be16(p + o);
  }
  uint32_t u32(size_t o) {
    if (o + 4 > n) return bad = true, 0;
    return gcax::be32(p + o);
  }
};

constexpr uint8_t kChSe = 0x01, kChFixedProgram = 0x02, kChOn = 0x80;  // SASND_CH_* (sasnd.h)
constexpr uint8_t kSeqDirect = 0x80;                                   // SASND_SEQ_DIRECT

struct Census {
  std::vector<std::string> synth_tones;  // where a tone / track names a synthesized wave ("... wave N")
  int tones = 0, se_tracks = 0;
  std::set<int> fixed_slots, song_slots;  // slots of SE-arrangement channels (fixed program) / non-fixed song channels
  bool se_all_fixed = true;               // every SE-arrangement channel has SASND_CH_FIXED_PROGRAM
  std::map<int, int> note_slots;          // note-ons per slot over all sequences
  int sequences = 0, events = 0;
};

void tone_at(Tbld& t, size_t tone, const std::string& where, Census& c, std::set<size_t>& seen) {
  if (!seen.insert(tone).second) return;
  c.tones++;
  const uint16_t wave = t.u16(tone + 2);
  if (wave >= 1 && wave < 0x100) c.synth_tones.push_back(where + " wave " + std::to_string(wave));
}

// The tones of a program (SasndProgram: type 0 key split, 1 drum map, 2 direct index; four layer offsets at +8).
void walk_program(Tbld& t, size_t program, const std::string& name, Census& c, std::set<size_t>& seen) {
  const uint8_t type = t.u8(program);
  for (int l = 0; l < 4 && !t.bad; l++) {
    const uint16_t offset = t.u16(program + 8 + 2 * l);
    if (offset == 0) continue;
    const size_t layer = program + offset;
    const std::string where = name + " layer " + std::to_string(l);
    if (type == 1) {
      const uint8_t key_lo = t.u8(layer + 0x20), key_hi = t.u8(layer + 0x21);
      for (int k = 0; key_lo + k <= key_hi && !t.bad; k++) {
        const uint16_t to = t.u16(layer + 0x22 + 2 * k);
        if (to != 0) tone_at(t, layer + to, where + " key " + std::to_string(key_lo + k), c, seen);
      }
    } else {
      const uint16_t last = t.u16(layer);  // tones 0..last (the key split reads one past its count when no key fits)
      for (uint32_t k = 0; k <= last && !t.bad; k++)
        tone_at(t, layer + 0x20 + 0x30 * k, where + " tone " + std::to_string(k), c, seen);
    }
  }
}

// One event block of a sequence (sasnd_seq_update): note-on slots into the census; stops at 0xFF.
void walk_events(Tbld& t, size_t p, bool direct, uint8_t& status, Census& c) {
  for (int guard = 0; guard < 100000 && !t.bad; guard++) {
    if (t.u8(p) == 0xFF) return;
    size_t q = p;
    if (t.u8(p) & 0x80) {
      status = t.u8(p);
      q = p + 1;
    }
    const uint8_t first = t.u8(q++);
    bool more = (first & 0x80) != 0;
    uint8_t cls = status & 0xF0;
    uint8_t velocity = 0;
    switch (cls) {
      case 0x90:
      case 0xA0:
      case 0xB0:
      case 0xF0: {
        const uint8_t data = t.u8(q++);
        velocity = data & 0x7F;
        more = (data & 0x80) != 0;
        break;
      }
      case 0xD0:
        if (direct) {  // a note-on with two more bytes (the status loses bit 6: 0xDN -> 0x9N)
          const uint8_t data = t.u8(q + 1);
          velocity = t.u8(q) & 0x7F;
          more = (data & 0x80) != 0;
          q += 2;
          cls = 0x90;
        }
        break;
      default:
        break;
    }
    c.events++;
    if (cls == 0x90 && velocity != 0) c.note_slots[status & 0xF]++;
    if (more) {
      p = q;
      continue;
    }
    const uint8_t delta = t.u8(q++);
    if (delta & 0x80) q++;
    p = q;
  }
  t.bad = true;  // no end
}

void walk_bank(int index, const uint8_t* tbld, size_t size, Census& all) {
  Tbld t{tbld, size};
  Census c;
  std::set<size_t> seen;
  const std::string pack = "PACK" + std::to_string(index);
  // program banks: u16 last index, then u16 offsets of the program lists; a list: u16 last index, u16 offsets
  const size_t programs = t.u32(0x1C);
  const uint16_t last_bank = t.u16(programs);
  for (uint32_t b = 0; b <= last_bank && !t.bad; b++) {
    const size_t list = programs + t.u16(programs + 2 * (b + 1));
    const uint16_t last_program = t.u16(list);
    for (uint32_t pg = 0; pg <= last_program && !t.bad; pg++) {
      const uint16_t offset = t.u16(list + 2 * (pg + 1));
      if (offset != 0)
        walk_program(t, list + offset, pack + " program bank " + std::to_string(b) + " program " + std::to_string(pg),
                     c, seen);
    }
  }
  if (const uint32_t fixed = t.u32(0x28)) walk_program(t, fixed, pack + " fixed program", c, seen);
  // sound effects: u32 offsets of their descriptions from +4 (up to the first description); tracks of `size` bytes
  if (const size_t se = t.u32(0x2C)) {
    const uint32_t first = t.u32(se + 4);
    const uint32_t count = first >= 4 ? (first - 4) / 4 : 0;
    for (uint32_t i = 0; i < count && !t.bad; i++) {
      const size_t desc = se + t.u32(se + 4 + 4 * i);
      const uint8_t last_track = t.u8(desc);
      size_t track = desc + 8;
      for (uint32_t k = 0; k <= last_track && !t.bad; k++) {
        c.se_tracks++;
        const uint16_t wave = t.u16(track + 2);
        if (wave >= 1 && wave < 0x100)
          c.synth_tones.push_back(pack + " sound effect " + std::to_string(i) + " track " + std::to_string(k) +
                                  " wave " + std::to_string(wave));
        const uint8_t step = t.u8(track);
        if (step == 0) t.bad = true;
        track += step;
      }
    }
  }
  // arrangements: the SE arrangement (offset at +0x3E) and the songs (count << 8 at +0x3C, offsets from +0x40), from
  // the songs table (+0x18); a count byte (last index), then 16-byte channel descriptors from +8 (flags, slot, ...)
  const size_t songs = t.u32(0x18);
  auto arrangement = [&](size_t a, bool se_arrangement) {
    const uint8_t last = t.u8(a);
    for (uint32_t i = 0; i <= last && !t.bad; i++) {
      const size_t d = a + 8 + 16 * i;
      const uint8_t flags = t.u8(d), slot = t.u8(d + 1);
      if (!(flags & kChOn)) continue;
      if (flags & kChFixedProgram)
        c.fixed_slots.insert(slot);
      else
        c.song_slots.insert(slot);
      if (se_arrangement && (!(flags & kChFixedProgram) || !(flags & kChSe))) c.se_all_fixed = false;
    }
  };
  if (const uint16_t se_arr = t.u16(0x3E)) arrangement(songs + se_arr, true);
  const uint32_t song_count = t.u16(0x3C) >> 8;
  for (uint32_t s = 0; s < song_count && !t.bad; s++)
    if (const uint16_t o = t.u16(0x40 + 2 * s)) arrangement(songs + o, false);
  // sequences: u8 last index, then be32 (id << 16 | offset of a sub-table); a sub-table: u8 last index, then be32
  // offsets of the sequences (0 = none), all from the sequence table
  const size_t table = t.u32(0x24);
  const uint8_t last_entry = t.u8(table);
  for (uint32_t j = 0; j <= last_entry && !t.bad; j++) {
    const size_t sub = table + (t.u32(table + 4 + 4 * j) & 0xFFFF);
    const uint8_t last_index = t.u8(sub);
    for (uint32_t idx = 0; idx <= last_index && !t.bad; idx++) {
      const uint32_t offset = t.u32(sub + 4 + 4 * idx);
      if (offset == 0) continue;
      const size_t seq = table + offset;
      c.sequences++;
      uint8_t status = 0;
      if (t.u8(seq) & kSeqDirect) {
        walk_events(t, seq + 1, true, status, c);
        continue;
      }
      // list entries (be32 op << 24 | value): 0x00 events at base + value, then the next entry; 0x80 a posted driver
      // command; 0x90 the list goes on at base + value; else the last events at base + value (none when 0)
      std::set<size_t> visited;
      size_t list = seq + 4;
      while (!t.bad && visited.insert(list).second) {
        const uint32_t entry = t.u32(list);
        list += 4;
        const uint32_t op = entry >> 24, value = entry & 0xFFFFFF;
        if (op == 0x00) {
          walk_events(t, seq + value, false, status, c);
        } else if (op == 0x80) {
          // (a driver command: song loads and sequence stops, no note-on)
        } else if (op == 0x90) {
          list = seq + value;
        } else {
          if (value != 0) walk_events(t, seq + value, false, status, c);
          break;
        }
      }
    }
  }

  CHECK(!t.bad);
  std::printf("%s: %s, %d tones, %d sound-effect tracks, %d sequences (%d events); SE arrangement slots", pack.c_str(),
              t.bad ? "NOT UNDERSTOOD" : "read", c.tones, c.se_tracks, c.sequences, c.events);
  for (int s : c.fixed_slots) std::printf(" %d", s);
  std::printf(", song channel slots");
  for (int s : c.song_slots) std::printf(" %d", s);
  std::printf("; note-ons by slot");
  for (const auto& [slot, n] : c.note_slots) std::printf(" %d:%d", slot, n);
  std::printf("\n");
  for (const std::string& s : c.synth_tones) std::printf("  synthesized wave: %s\n", s.c_str());

  // the one synthesized tone: program bank 0 / program 0 / layer 0 / tone 0, wave 1
  CHECK(c.synth_tones.size() == 1 && c.synth_tones[0] == pack + " program bank 0 program 0 layer 0 tone 0 wave 1");
  CHECK(c.tones > 1 && c.sequences > 0);
  // the SE arrangement's channels play the fixed program; the song channels (the only ones that can play program 0)
  // have slots of their own; every note-on is on a slot of an SE-arrangement channel, none on a song channel's
  CHECK(c.se_all_fixed && !c.fixed_slots.empty() && !c.song_slots.empty());
  for (const auto& [slot, n] : c.note_slots) {
    CHECK(c.fixed_slots.count(slot) == 1);
    CHECK(c.song_slots.count(slot) == 0);
  }
  for (int s : c.song_slots) all.song_slots.insert(s);
  for (const auto& [slot, n] : c.note_slots) all.note_slots[slot] += n;
  all.synth_tones.insert(all.synth_tones.end(), c.synth_tones.begin(), c.synth_tones.end());
}

}  // namespace

int main() {
  const char* data = std::getenv("FZGX_DATA");
  const std::filesystem::path dir = std::filesystem::path(data ? data : "") / "files" / "snd" / "normal_se";
  if (data == nullptr || *data == 0 || !std::filesystem::exists(dir / "PACK0.bin")) {
    std::printf("FZGX_DATA not set to a data folder: synthesized waves test skipped\n");
    return 77;
  }
  Census all;
  for (int i = 0; i < 4; i++) {
    std::ifstream f(dir / ("PACK" + std::to_string(i) + ".bin"), std::ios::binary);
    const std::vector<uint8_t> file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    gcax::Bank bank;
    CHECK(gcax::parse(file.data(), file.size(), bank));
    if (bank.tbld == nullptr) continue;
    walk_bank(i, bank.tbld, bank.tbld_size, all);
  }
  // across the banks too: no note-on slot of any bank is a song channel's slot of any bank
  for (const auto& [slot, n] : all.note_slots) CHECK(all.song_slots.count(slot) == 0);
  CHECK(all.synth_tones.size() == 4);
  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("no sound of the four banks plays a synthesized wave (only the unused program-0 tone names one)\n");
  return 0;
}
