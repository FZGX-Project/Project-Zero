// main.dol's objects for the game (src/app/dol_assets.h, tools/extract/dol.h; ctest app_dol_assets).
//
// Always: a made-up DOL file (no disc bytes): its header read back, objects found by console address at the right
// file offset, refused across the end of a section, in a gap between sections, past the end of the file, before any
// section, with size 0; damaged headers refused; dol_assets refusing files whose objects are missing or have other
// bytes (the game then keeps its black logo and silent waves: boot_logo() / synth_waves() stay nullptr).
// With FZGX_DATA (the extracted data folder; else exit code 77 = skipped after the part above): the folder's
// sys/main.dol is the supported release (its SHA-1 from tools/extract/known_hashes.inc); the logo and the waves sit in
// the sections and at the file offsets the header gives (D3 .data and D2 .rodata); copies with one byte or one pointer
// changed are refused; the real file is taken and the buffers hold exactly its bytes, 32-byte aligned; the game's
// pointers in .sdata / .sdata2 hold the objects' addresses; the logo is a 640x480 CMPR picture whose non-zero blocks
// lie only in the two bands of "Nintendo" and "SEGA"; the waves are 42 cycles of 100 samples, none silent, the first a
// sine, followed by the words 1, 2, 0, 0. Only addresses, sizes, offsets and hashes are written here, never disc bytes.
// Always too: the start-up logo's hold (src/app/boot_logo_hold.h): kBootLogoHoldRetraces only in a player's real-time
// run, 0 in headless, scripted, --frames, virtual-time runs and the launcher's test mode, the input script's
// "!boot-logo-hold=N" in any run, --boot-logo-hold N over everything.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "boot_logo_hold.h"
#include "bytes.h"
#include "dol.h"
#include "dol_assets.h"
#include "sha1.h"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                                                 \
    }                                                                               \
  } while (0)

namespace da = fzgx::app::dol_assets;

const struct {
  const char* path;
  const char* sha1;
} kKnownHashes[] = {
#include "known_hashes.inc"
};

// A made-up DOL: header + sections; `sections` = {index, file offset, address, size}.
struct MadeSection {
  int index;
  uint32_t offset, address, size;
};
std::vector<uint8_t> make_dol(const std::vector<MadeSection>& sections, size_t file_size) {
  std::vector<uint8_t> d(file_size, 0);
  for (const MadeSection& s : sections) {
    fzgx::write_be32(&d[0x00 + 4 * s.index], s.offset);
    fzgx::write_be32(&d[0x48 + 4 * s.index], s.address);
    fzgx::write_be32(&d[0x90 + 4 * s.index], s.size);
    for (uint32_t i = 0; i < s.size && s.offset + i < file_size; i++) d[s.offset + i] = (uint8_t)(s.index * 16 + i);
  }
  fzgx::write_be32(&d[0xD8], 0x80020000u);
  fzgx::write_be32(&d[0xDC], 0x1000u);
  fzgx::write_be32(&d[0xE0], 0x80003100u);
  return d;
}

void test_made_up_dol() {
  // T0 0x80003100 (0x40 bytes at 0x100), D0 = section 7 at 0x80010000 (0x80 bytes at 0x140), D1 = section 8 at
  // 0x80010100 (0x20 bytes at 0x1C0): a gap 0x80010080..0x800100FF between D0 and D1
  const std::vector<MadeSection> sections = {
      {0, 0x100, 0x80003100u, 0x40}, {7, 0x140, 0x80010000u, 0x80}, {8, 0x1C0, 0x80010100u, 0x20}};
  const std::vector<uint8_t> dol = make_dol(sections, 0x1E0);
  fzgx::DolHeader h;
  CHECK(fzgx::dol_parse_header(dol.data(), dol.size(), h));
  CHECK(h.sections[0].file_offset == 0x100 && h.sections[0].address == 0x80003100u && h.sections[0].size == 0x40);
  CHECK(h.sections[7].file_offset == 0x140 && h.sections[7].address == 0x80010000u && h.sections[7].size == 0x80);
  CHECK(h.sections[8].size == 0x20 && h.sections[1].size == 0 && h.sections[17].size == 0);
  CHECK(h.bss_address == 0x80020000u && h.bss_size == 0x1000u && h.entry == 0x80003100u);

  const uint8_t* p = nullptr;
  CHECK(fzgx::dol_object(dol, 0x80010010u, 0x10, &p) && p == dol.data() + 0x150);
  CHECK(fzgx::dol_object(dol, 0x80003100u, 0x40, &p) && p == dol.data() + 0x100);  // a whole section
  CHECK(fzgx::dol_object(dol, 0x8001007Fu, 1, &p) && p == dol.data() + 0x1BF);     // its last byte
  CHECK(fzgx::dol_object(dol, 0x80010100u, 0x20, &p) && p == dol.data() + 0x1C0);
  p = nullptr;
  CHECK(!fzgx::dol_object(dol, 0x80010078u, 0x10, &p) && p == nullptr);  // across the end of D0 (into the gap)
  CHECK(!fzgx::dol_object(dol, 0x80010090u, 4, &p));                     // in the gap
  CHECK(!fzgx::dol_object(dol, 0x80010110u, 0x20, &p));                  // past the end of D1 (= the file's end)
  CHECK(!fzgx::dol_object(dol, 0x80003000u, 4, &p));                     // before every section
  CHECK(!fzgx::dol_object(dol, 0x800030FCu, 8, &p));                     // starting before a section
  CHECK(!fzgx::dol_object(dol, 0x80010010u, 0, &p));                     // size 0
  CHECK(!fzgx::dol_object(dol, 0xFFFFFFF0u, 0x20, &p));                  // (no wrap-around at the top)

  // damaged files: shorter than the header, a section past the end of the file
  const std::vector<uint8_t> short_file(dol.begin(), dol.begin() + 0xF0);
  CHECK(!fzgx::dol_parse_header(short_file.data(), short_file.size(), h));
  CHECK(!fzgx::dol_object(short_file, 0x80003100u, 4, &p));
  const std::vector<uint8_t> cut(dol.begin(), dol.begin() + 0x1D0);  // D1 runs past the end
  CHECK(!fzgx::dol_parse_header(cut.data(), cut.size(), h));
  CHECK(!fzgx::dol_object(cut, 0x80010010u, 4, &p));
  std::vector<uint8_t> huge = dol;
  fzgx::write_be32(&huge[0x90 + 4 * 7], 0xFFFFFF00u);  // a size that would wrap around in 32 bits
  CHECK(!fzgx::dol_parse_header(huge.data(), huge.size(), h));
}

void test_refusals_made_up() {
  std::string why;
  CHECK(!da::load_from({}, why) && why == "an empty file");  // (an interrupted copy; a missing one: "no sys/main.dol")
  // a DOL without the objects' sections
  const std::vector<uint8_t> empty_sections = make_dol({{0, 0x100, 0x80003100u, 0x40}}, 0x140);
  why.clear();
  CHECK(!da::load_from(empty_sections, why) && why == "no section holds the start-up logo");
  // a DOL whose sections hold the objects' addresses but other bytes (the black / silent fallback)
  const uint32_t logo_off = 0x100, waves_off = logo_off + da::kBootLogo.size;
  const std::vector<uint8_t> other_bytes = make_dol({{7, logo_off, da::kBootLogo.address, da::kBootLogo.size},
                                                     {8, waves_off, da::kSynthWaves.address, da::kSynthWaves.size}},
                                                    waves_off + da::kSynthWaves.size);
  why.clear();
  CHECK(!da::load_from(other_bytes, why) && why == "the bytes of the start-up logo differ");
  CHECK(da::boot_logo() == nullptr && da::synth_waves() == nullptr);
  // no data folder there: the fallback's log line
  CHECK(!da::load("no such data folder"));
  CHECK(da::boot_logo() == nullptr && da::synth_waves() == nullptr);
}

std::vector<uint8_t> read_file(const std::filesystem::path& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// The 4x4 blocks of a GX_TF_CMPR picture: 8x8 tiles in rows, each 4 blocks of 8 bytes (top left, top right, bottom
// left, bottom right). Calls fn(block_x, block_y, bytes).
template <typename Fn>
void for_each_cmpr_block(const uint8_t* image, int width, int height, Fn fn) {
  const int tiles_x = width / 8, tiles_y = height / 8;
  for (int ty = 0; ty < tiles_y; ty++)
    for (int tx = 0; tx < tiles_x; tx++)
      for (int b = 0; b < 4; b++)
        fn(tx * 2 + (b & 1), ty * 2 + (b >> 1), image + ((size_t)(ty * tiles_x + tx) * 4 + b) * 8);
}

void test_data(const std::string& data_dir) {
  const std::vector<uint8_t> dol = read_file(std::filesystem::path(data_dir) / "sys" / "main.dol");
  CHECK(!dol.empty());
  if (dol.empty()) return;
  // the supported release's main.dol (the extractor checked it too)
  CHECK(std::string(kKnownHashes[0].path) == "sys/main.dol");
  CHECK(fzgx::sha1_hex(dol.data(), dol.size()) == kKnownHashes[0].sha1);

  // where the header puts the objects: the logo in D3 (.data, section 10), the waves in D2 (.rodata, section 9)
  fzgx::DolHeader h;
  CHECK(fzgx::dol_parse_header(dol.data(), dol.size(), h));
  const uint8_t* logo = nullptr;
  const uint8_t* waves = nullptr;
  CHECK(fzgx::dol_object(dol, da::kBootLogo.address, da::kBootLogo.size, &logo));
  CHECK(fzgx::dol_object(dol, da::kSynthWaves.address, da::kSynthWaves.size, &waves));
  if (logo == nullptr || waves == nullptr) return;
  CHECK(logo - dol.data() == 0x92EC0 && h.sections[10].address <= da::kBootLogo.address &&
        da::kBootLogo.address + da::kBootLogo.size <= h.sections[10].address + h.sections[10].size);
  CHECK(waves - dol.data() == 0x8FD40 && h.sections[9].address <= da::kSynthWaves.address &&
        da::kSynthWaves.address + da::kSynthWaves.size <= h.sections[9].address + h.sections[9].size);
  CHECK(fzgx::sha1_hex(logo, da::kBootLogo.size) == da::kBootLogo.sha1);
  CHECK(fzgx::sha1_hex(waves, da::kSynthWaves.size) == da::kSynthWaves.sha1);
  // the game's pointers: .sdata 0x801A63D0 (D4, section 11) and .sdata2 0x801A7348 (D5, section 12)
  const uint8_t* slot = nullptr;
  CHECK(fzgx::dol_object(dol, da::kBootLogo.pointer_address, 4, &slot) &&
        fzgx::read_be32(slot) == da::kBootLogo.address);
  CHECK(h.sections[11].address <= da::kBootLogo.pointer_address &&
        da::kBootLogo.pointer_address < h.sections[11].address + h.sections[11].size);
  CHECK(fzgx::dol_object(dol, da::kSynthWaves.pointer_address, 4, &slot) &&
        fzgx::read_be32(slot) == da::kSynthWaves.address);
  CHECK(h.sections[12].address <= da::kSynthWaves.pointer_address &&
        da::kSynthWaves.pointer_address < h.sections[12].address + h.sections[12].size);

  // copies with one byte of an object or one pointer changed are refused (before the real file: the first success
  // fixes the buffers)
  std::string why;
  std::vector<uint8_t> changed = dol;
  changed[(logo - dol.data()) + 0x8000] ^= 1;
  CHECK(!da::load_from(changed, why) && why == "the bytes of the start-up logo differ");
  changed = dol;
  changed[(waves - dol.data()) + da::kSynthWaves.size - 1] ^= 1;  // (the tail after the waves counts too)
  CHECK(!da::load_from(changed, why) && why == "the bytes of the synthesized waves differ");
  changed = dol;
  CHECK(fzgx::dol_object(changed, da::kSynthWaves.pointer_address, 4, &slot));
  changed[slot - changed.data() + 3] ^= 0x20;
  CHECK(!da::load_from(changed, why) && why == "the game's pointer at 0x801A7348 does not hold 0x80092D40");
  CHECK(da::boot_logo() == nullptr && da::synth_waves() == nullptr);

  // the real file through the data folder, as the program reads it
  CHECK(da::load(data_dir));
  const uint8_t* got_logo = static_cast<const uint8_t*>(da::boot_logo());
  const uint8_t* got_waves = static_cast<const uint8_t*>(da::synth_waves());
  CHECK(got_logo != nullptr && got_waves != nullptr);
  if (got_logo == nullptr || got_waves == nullptr) return;
  CHECK(std::memcmp(got_logo, logo, da::kBootLogo.size) == 0);
  CHECK(std::memcmp(got_waves, waves, da::kSynthWaves.size) == 0);
  CHECK(((uintptr_t)got_logo & 31) == 0 && ((uintptr_t)got_waves & 31) == 0);
  CHECK(da::load_from({}, why) && da::boot_logo() == got_logo);  // later calls change nothing

  // the logo: 640x480 CMPR, non-zero blocks only in the bands of "Nintendo" (pixels y 96-195, x 108-531) and "SEGA"
  // (y 256-383, x 132-507), both used
  int in_band[2] = {0, 0}, outside = 0;
  int min_x[2] = {1000, 1000}, max_x[2] = {-1, -1}, min_y[2] = {1000, 1000}, max_y[2] = {-1, -1};
  for_each_cmpr_block(got_logo, 640, 480, [&](int bx, int by, const uint8_t* block) {
    bool zero = true;
    for (int i = 0; i < 8; i++) zero = zero && block[i] == 0;
    if (zero) return;
    const int x = bx * 4, y = by * 4;
    const int band = y >= 96 && y + 3 <= 195 && x >= 108 && x + 3 <= 531    ? 0
                     : y >= 256 && y + 3 <= 383 && x >= 132 && x + 3 <= 507 ? 1
                                                                            : -1;
    if (band < 0) {
      outside++;
      return;
    }
    in_band[band]++;
    min_x[band] = std::min(min_x[band], x), max_x[band] = std::max(max_x[band], x + 3);
    min_y[band] = std::min(min_y[band], y), max_y[band] = std::max(max_y[band], y + 3);
  });
  std::printf(
      "logo: non-zero CMPR blocks: %d in the Nintendo band (x %d-%d, y %d-%d), %d in the SEGA band (x %d-%d, "
      "y %d-%d), %d elsewhere\n",
      in_band[0], min_x[0], max_x[0], min_y[0], max_y[0], in_band[1], min_x[1], max_x[1], min_y[1], max_y[1], outside);
  CHECK(outside == 0 && in_band[0] > 0 && in_band[1] > 0 && in_band[0] + in_band[1] == 4472);
  CHECK(min_y[0] == 96 && max_y[0] == 195 && min_y[1] == 256 && max_y[1] == 383);

  // the waves: 42 cycles of 100 big-endian PCM16 samples, none silent; the first is a sine (its first harmonic holds
  // over 99 % of the amplitude: correlation with a sine of the best phase above 0.99); then the words 1, 2, 0, 0
  for (int cycle = 0; cycle < 42; cycle++) {
    int peak = 0;
    for (int k = 0; k < 100; k++)
      peak = std::max(peak, std::abs((int)(int16_t)fzgx::read_be16(got_waves + cycle * 200 + k * 2)));
    CHECK(peak > 0);
  }
  double mean = 0.0;
  for (int k = 0; k < 100; k++) mean += (int16_t)fzgx::read_be16(got_waves + k * 2) / 100.0;
  double re = 0.0, im = 0.0, energy = 0.0;
  for (int k = 0; k < 100; k++) {
    const double x = (int16_t)fzgx::read_be16(got_waves + k * 2) - mean;
    const double angle = 2.0 * 3.14159265358979323846 * k / 100.0;
    re += x * std::cos(angle);
    im += x * std::sin(angle);
    energy += x * x;
  }
  const double correlation = energy > 0.0 ? std::sqrt(2.0 * (re * re + im * im) / 100.0 / energy) : 0.0;
  std::printf("waves: wave 1 correlates %.5f with a sine\n", correlation);
  CHECK(correlation > 0.99);
  CHECK(fzgx::read_be32(got_waves + 0x20D0) == 1 && fzgx::read_be32(got_waves + 0x20D4) == 2 &&
        fzgx::read_be32(got_waves + 0x20D8) == 0 && fzgx::read_be32(got_waves + 0x20DC) == 0);
}

void test_boot_logo_hold_rule() {
  using fzgx::app::boot_logo_hold_for;
  using fzgx::app::BootLogoRun;
  using fzgx::app::kBootLogoHoldRetraces;
  CHECK(kBootLogoHoldRetraces == 40);  // measured: the original's 49 retraces - the port's 9 (STATUS.md 0.5.0)
  const BootLogoRun player;            // a window, no script, no --frames, real time, not the launcher's test mode
  CHECK(boot_logo_hold_for(player).retraces == kBootLogoHoldRetraces);
  BootLogoRun r = player;
  r.headless = true;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  r = player;
  r.input_script = true;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  r = player;
  r.frames = 100;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  r = player;
  r.virtual_time = true;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  r = player;
  r.launcher_test = true;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  // the input script's setting (a problem report's input.txt), in a scripted or a headless virtual-time run
  r = player;
  r.input_script = true;
  r.script = 40;
  CHECK(boot_logo_hold_for(r).retraces == 40);
  r.headless = r.virtual_time = true;
  r.frames = 500;
  CHECK(boot_logo_hold_for(r).retraces == 40);
  r.script = 0;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  // --boot-logo-hold N wins over everything, also over the script and in a player's run
  r.option = 7;
  CHECK(boot_logo_hold_for(r).retraces == 7);
  r = player;
  r.option = 0;
  CHECK(boot_logo_hold_for(r).retraces == 0);
  // every answer has a reason for the session log
  CHECK(boot_logo_hold_for(player).why != nullptr && boot_logo_hold_for(r).why != nullptr);
}

}  // namespace

int main() {
  test_made_up_dol();
  test_refusals_made_up();
  test_boot_logo_hold_rule();
  int result = 0;
  const char* data = std::getenv("FZGX_DATA");
  if (data != nullptr && *data != 0 && std::filesystem::exists(std::filesystem::path(data) / "sys" / "main.dol")) {
    test_data(data);
  } else {
    std::printf("FZGX_DATA not set to a data folder: the main.dol part is skipped\n");
    result = 77;
  }
  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all dol assets tests passed%s\n", result == 77 ? " (without main.dol)" : "");
  return result;
}
