// The objects of main.dol the application hands to the game at start: the start-up logo and the synthesized waves
// (dol_assets.h).
#include "dol_assets.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "bytes.h"
#include "card/storage.h"
#include "dol.h"
#include "sha1.h"

namespace fzgx::app::dol_assets {

const Object kBootLogo = {"the start-up logo", 0x80095EC0u, 0x25800u, "2efdf2613b9d85c356b50ba942665c015abc97cb",
                          0x801A63D0u};
const Object kSynthWaves = {"the synthesized waves", 0x80092D40u, 0x20E0u, "1fbd544b9d6554956fe510a3fa3fb9d432392797",
                            0x801A7348u};

namespace {

// The buffers the game reads (its pointers point here after a load): written once, by the first successful load,
// before the game starts, never freed. Aligned like the console's objects (GX textures want 32 bytes).
alignas(32) uint8_t g_boot_logo[0x25800];
alignas(32) uint8_t g_synth_waves[0x20E0];
bool g_loaded = false;

struct Target {
  const Object& object;
  uint8_t* buffer;
  size_t buffer_size;
};

std::string hex32(uint32_t v) {
  char text[16];
  std::snprintf(text, sizeof text, "0x%08X", (unsigned)v);
  return text;
}

}  // namespace

bool load_from(const std::vector<uint8_t>& dol, std::string& why) {
  if (g_loaded) return true;
  const Target targets[] = {{kBootLogo, g_boot_logo, sizeof g_boot_logo},
                            {kSynthWaves, g_synth_waves, sizeof g_synth_waves}};
  DolHeader header;
  if (!dol_parse_header(dol.data(), dol.size(), header)) {
    why = dol.empty() ? "an empty file" : "not a program file (DOL)";  // (a missing file: load's "no sys/main.dol")
    return false;
  }
  const uint8_t* bytes[2] = {};
  for (size_t i = 0; i < 2; i++) {
    const Object& o = targets[i].object;
    if (o.size != targets[i].buffer_size || !dol_object(dol, o.address, o.size, &bytes[i])) {
      why = "no section holds " + std::string(o.name);
      return false;
    }
    if (sha1_hex(bytes[i], o.size) != o.sha1) {
      why = "the bytes of " + std::string(o.name) + " differ";
      return false;
    }
    const uint8_t* pointer = nullptr;
    if (!dol_object(dol, o.pointer_address, 4, &pointer) || read_be32(pointer) != o.address) {
      why = "the game's pointer at " + hex32(o.pointer_address) + " does not hold " + hex32(o.address);
      return false;
    }
  }
  for (size_t i = 0; i < 2; i++) std::memcpy(targets[i].buffer, bytes[i], targets[i].object.size);
  g_loaded = true;
  return true;
}

bool load(const std::string& data_dir) {
  bool ok = g_loaded;
  std::string why;
  if (!ok) {
    const std::filesystem::path path = fzgx::port::storage::from_utf8(data_dir) / "sys" / "main.dol";
    std::ifstream f(path, std::ios::binary);
    if (!f) {
      why = "no sys/main.dol";
    } else {
      const std::vector<uint8_t> dol((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      ok = load_from(dol, why);
    }
  }
  if (ok)
    std::printf("data: sys/main.dol: the start-up logo and the synthesized sound waves read\n");
  else
    std::printf(
        "data: sys/main.dol missing or not the supported release (%s): the start-up logo stays black, the "
        "synthesized waves silent\n",
        why.c_str());
  return ok;
}

const void* boot_logo() { return g_loaded ? g_boot_logo : nullptr; }
const void* synth_waves() { return g_loaded ? g_synth_waves : nullptr; }

}  // namespace fzgx::app::dol_assets
