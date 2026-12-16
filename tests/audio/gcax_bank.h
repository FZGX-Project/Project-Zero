// Reader for the sasnd sound-effect banks (snd/normal_se/PACK*.bin), for the development tools
// and tests only: in the product the game's own sasnd code (main.dol) loads these banks and drives
// AX with them. Layout, as read by the sasnd bank loader (main.dol 0x80066C14) and the voice
// key-on code (0x8005DCEC); all fields big-endian:
//
//   0x00  "gcaxDTPK" chunk: +0x08 version (>= 0x02280000), +0x0C size after the 0x20 header;
//         0x80 bytes of pack settings follow the chunk header
//   0xA0  "gcaxTBLD" chunk, 0x20 header (+0x0C data size), data copied to main memory:
//         +0x00 bank id, +0x04 bank number, +0x09 tone count, +0x0C / +0x0D pan / aux setup,
//         +0x18.. offsets of the driver's sub-tables; +0x38 = offset of the wave table:
//         u32 last index, then 0x44-byte wave entries (wave id 0x100 + index)
//   ....  "gcaxPCMD" chunk, 0x20 header (+0x0C data size), data copied to ARAM by ARQ; wave
//         offsets are relative to the start of that data
//
// Wave entry (0x44 bytes):
//   +0x00 u32 byte offset of the wave in the PCMD data
//   +0x04 u32 loop start, +0x08 u32 end: relative AX addresses (nibbles for ADPCM, counted from
//         the first frame header; samples for PCM)
//   +0x0C u16 coefs[16], +0x2C gain, +0x2E pred_scale, +0x30 yn1, +0x32 yn2 (AXPBADPCM order)
//   +0x34 loop pred_scale, +0x36 loop yn1, +0x38 loop yn2 (AXPBADPCMLOOP order)
//   +0x3A u8 flags: bits 0-1 format (0 PCM16, 1 PCM8, 2 DSP-ADPCM), bit 2 loop
//   +0x3B u8 (1 = the key-on code computes an extra level from a curve table)
//   +0x3C u16 sample rate, +0x40 u32 size in bytes
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gcax {

inline uint32_t be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
inline uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

enum class Format { kPcm16 = 0, kPcm8 = 1, kAdpcm = 2 };

struct Wave {
  uint32_t offset = 0, loop_start = 0, end = 0, size = 0;
  int16_t coefs[16] = {};
  uint16_t gain = 0, ps = 0, yn1 = 0, yn2 = 0, lps = 0, lyn1 = 0, lyn2 = 0;
  uint8_t flags = 0, curve = 0;
  uint16_t rate = 0;
  Format format() const { return (flags & 3) == 0 ? Format::kPcm16 : (flags & 3) == 1 ? Format::kPcm8 : Format::kAdpcm; }
  bool loop() const { return (flags & 4) != 0; }
};

// Sample index of a relative AX address (see the entry layout).
inline uint32_t sample_of(const Wave& w, uint32_t addr) {
  if (w.format() != Format::kAdpcm) return addr;
  return (addr / 16) * 14 + (addr % 16 >= 2 ? addr % 16 - 2 : 0);
}
inline uint32_t sample_count(const Wave& w) { return sample_of(w, w.end) + 1; }

struct Bank {
  uint32_t version = 0, bank_id = 0, tone_count = 0, last_index = 0;
  const uint8_t* tbld = nullptr;  // TBLD data
  uint32_t tbld_size = 0;
  const uint8_t* pcmd = nullptr;  // PCMD data (what goes to ARAM)
  uint32_t pcmd_size = 0;
  std::vector<Wave> waves;
};

inline bool is_bank(const uint8_t* p, size_t n) { return n >= 0xC0 && !std::memcmp(p, "gcaxDTPK", 8); }

// Parses a PACK file held in memory (the pointers in `out` point into it).
inline bool parse(const uint8_t* p, size_t n, Bank& out) {
  if (!is_bank(p, n) || std::memcmp(p + 0xA0, "gcaxTBLD", 8)) return false;
  out.version = be32(p + 8);
  out.tbld_size = be32(p + 0xAC);
  out.tbld = p + 0xC0;
  const size_t pcmd_chunk = 0xC0 + size_t(out.tbld_size);
  if (pcmd_chunk + 0x20 > n || std::memcmp(p + pcmd_chunk, "gcaxPCMD", 8)) return false;
  out.pcmd_size = be32(p + pcmd_chunk + 0xC);
  out.pcmd = p + pcmd_chunk + 0x20;
  if (pcmd_chunk + 0x20 + out.pcmd_size > n) return false;
  const uint8_t* t = out.tbld;
  out.bank_id = be32(t);
  out.tone_count = t[9];
  const uint32_t wt = be32(t + 0x38);
  if (wt + 4 > out.tbld_size) return false;
  out.last_index = be32(t + wt);
  out.waves.clear();
  for (uint32_t i = 0; i <= out.last_index; i++) {
    const uint32_t at = wt + 4 + i * 0x44;
    if (at + 0x44 > out.tbld_size) return false;
    const uint8_t* e = t + at;
    Wave w;
    w.offset = be32(e);
    w.loop_start = be32(e + 4);
    w.end = be32(e + 8);
    for (int k = 0; k < 16; k++) w.coefs[k] = static_cast<int16_t>(be16(e + 0xC + 2 * k));
    w.gain = be16(e + 0x2C);
    w.ps = be16(e + 0x2E);
    w.yn1 = be16(e + 0x30);
    w.yn2 = be16(e + 0x32);
    w.lps = be16(e + 0x34);
    w.lyn1 = be16(e + 0x36);
    w.lyn2 = be16(e + 0x38);
    w.flags = e[0x3A];
    w.curve = e[0x3B];
    w.rate = be16(e + 0x3C);
    w.size = be32(e + 0x40);
    out.waves.push_back(w);
  }
  return true;
}

}  // namespace gcax
