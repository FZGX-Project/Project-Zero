/* The objects of the disc's main.dol the application hands to the game at start (0.5.0, docs/ARCHITECTURE.md): the
 * start-up logo image (the Nintendo / SEGA screen, main.dol .data 0x80095EC0) and the sound driver's synthesized waves
 * (.rodata 0x80092D40). Both are disc data, never part of the program: they are read from the user's extracted
 * <data>/sys/main.dol (the extractor writes it and checks its SHA-1, so every data folder has it), found by their
 * console address through the DOL header's section table (tools/extract/dol.h), each checked by its SHA-1, and copied
 * into buffers of the program that are never written again. When main.dol is missing or is another release's, the
 * game keeps its fallbacks (a black logo, silent waves) and the session log says so in one line; the game runs on. */
#ifndef FZGX_APP_DOL_ASSETS_H
#define FZGX_APP_DOL_ASSETS_H

#ifdef __cplusplus
extern "C" {
#endif

/* dol_assets_game.c: points the game's g_boot_logo_image (dol/main.h) and g_sasnd_synth_waves (dol/sasnd.h) at the
 * buffers; a NULL argument keeps the game's fallback. Call before game_main. */
void dol_assets_game_apply(const void* boot_logo, const void* synth_waves);

#ifdef __cplusplus
}

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fzgx::app::dol_assets {

// One object of main.dol: its console address and size, the SHA-1 of its bytes (40 lowercase hex digits), and the
// address of the game's pointer to it with the value that pointer has in main.dol (a check that the object is what
// the game's code draws or copies).
struct Object {
  const char* name;
  uint32_t address;
  uint32_t size;
  const char* sha1;
  uint32_t pointer_address;
};

// The start-up logo: 640x480 texels GX_TF_CMPR; the pointer is main.dol .sdata 0x801A63D0 (read by the logo screen's
// texture set-up, main.dol 0x80005AF0).
extern const Object kBootLogo;
// The synthesized waves: 42 cycles of 100 PCM16 samples and the 16 bytes after them (sasnd_init copies 0x20E0 bytes);
// the pointer is main.dol .sdata2 0x801A7348 (read by sasnd_init, main.dol 0x80068E28).
extern const Object kSynthWaves;

// Takes both objects from `dol` (a main.dol in memory). All or nothing: false (and `why` says why) when the header
// cannot be read, an object or a pointer does not lie inside one section, an object's SHA-1 differs, or a pointer does
// not hold its object's address; then nothing is copied. After the first success the buffers keep their bytes and
// every later call returns true at once.
bool load_from(const std::vector<uint8_t>& dol, std::string& why);
// Reads <data_dir>/sys/main.dol and takes the objects (load_from). Writes one session-log line either way:
// "data: sys/main.dol: the start-up logo and the synthesized sound waves read", or "data: sys/main.dol missing or not
// the supported release (<why>): the start-up logo stays black, the synthesized waves silent".
bool load(const std::string& data_dir);
// The buffers (32-byte aligned, as the console's objects), nullptr until a load succeeded.
const void* boot_logo();
const void* synth_waves();

}  // namespace fzgx::app::dol_assets

#endif

#endif
