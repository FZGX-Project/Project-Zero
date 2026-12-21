// The Vulkan backend's GX draw pipelines: the pipeline key and the learned list file (vk_pipelines.cpp;
// docs/RENDERER.md "Pipelines"). This part needs no GPU (tests/render/test_pipeline_list.cpp tests it).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "../backend.h"

namespace fzgx::render::vk {

// A pipeline key packs the parts of a RasterState that are Vulkan pipeline state (the rest is dynamic state) into 18
// bits: bits 0-1 topology, 2-3 blend mode (GXBlendMode), 4-6 source factor and 7-9 destination factor (blend mode
// GX_BM_BLEND only, else 0), 10-13 logic op (GX_BM_LOGIC only, else 0), 14 colour update, 15 alpha update, 16 constant
// destination alpha, 17 z texture (the second fragment shader). kPipelineKeyLayout numbers this layout: whoever changes
// it counts it up, so that learned lists of the old layout are dropped (their keys would mean other pipelines) and the
// list in pipeline_keys.inc no longer compiles until it is recorded again (tools/render/pipeline_keys.py).
#ifdef __APPLE__
// macOS: bit 18 is set for the draws whose alpha test keeps every pixel (RasterState::alpha_test false). Their shader
// has no discard, so Apple's GPUs shade only the visible surface of a pixel (docs/RENDERER.md "macOS: MoltenVK"). The
// key lists are the other systems': the worker makes a listed key with and without the bit.
constexpr uint32_t kPipelineKeyBits = 19;
constexpr uint32_t kKeepsAllPixels = 1u << 18;
#else
constexpr uint32_t kPipelineKeyBits = 18;
#endif
constexpr uint32_t kPipelineKeyCount = 1u << kPipelineKeyBits;
constexpr int kPipelineKeyLayout = 1;

// The EFB clear pipelines (vk_draw.cpp clear_efb: one per write mask, colour 1 | alpha 2 | depth 4; mask 0 clears
// nothing, so masks 1..7 are made) live in the same table as the GX keys and are pre-built by the same worker: the
// table's slot kPipelineKeyCount + mask. kPipelineSlots: the table's size.
constexpr uint32_t kClearMaskCount = 8;
constexpr uint32_t kPipelineSlots = kPipelineKeyCount + kClearMaskCount;
constexpr uint32_t clear_pipeline_slot(uint32_t mask) { return kPipelineKeyCount + (mask & (kClearMaskCount - 1)); }

// Edge smoothing (docs/RENDERER.md "Edge smoothing"): the EFB's samples per pixel and whether every sample is shaded
// are pipeline state too. A pipeline is identified by its key and the *sample mode* in use: 0 = one sample (off), 1..3
// = MSAA 2x / 4x / 8x, 4..6 = supersampling 2x / 4x / 8x. Each sample mode has a table of slots of its own (above,
// made when the mode is first used); the key lists (pipeline_keys.inc, the learned list) hold keys without the sample
// mode, because every mode needs the same keys: the worker makes the lists' keys for the sample mode in use, and again
// for another one after a switch. So kPipelineKeyLayout stays 1 and the lists stay valid.
constexpr uint32_t kSampleModes = 7;
constexpr uint32_t sample_mode(int samples, bool shading) {
  const uint32_t log2 = samples >= 8 ? 3u : samples >= 4 ? 2u : samples >= 2 ? 1u : 0u;
  return log2 == 0 ? 0u : log2 + (shading ? 3u : 0u);
}
constexpr int sample_mode_samples(uint32_t mode) { return mode == 0 ? 1 : 1 << ((mode - 1) % 3 + 1); }
constexpr bool sample_mode_shading(uint32_t mode) { return mode >= 4; }
const char* sample_mode_name(uint32_t mode);  // "1 sample", "MSAA 2x" ... "SSAA 8x" (log lines)

uint32_t pipeline_key(const RasterState& rs);
#ifdef __APPLE__
// The logic op GX_LO_INV, which Metal's blending does instead (gx.frag -DMETAL draws white for it).
bool inverts_destination(const RasterState& rs);
#endif
// The pipeline state of a key: the RasterState fields the key holds (the others keep their defaults);
// pipeline_key(pipeline_key_state(k)) == k for every key pipeline_key makes.
RasterState pipeline_key_state(uint32_t key);

// The learned list: the pipelines this computer had to make while the game was drawing because no list had them
// (<save>/vulkan_pipelines.txt); the next start builds them on the worker thread with the others. The file is text:
// the first line is kLearnedListHeader followed by the key layout ("... key layout 1"), then one key per line in hex
// ("0x0a4d1"); lines starting with '#' are comments. A file whose first line is not the header of this layout is
// dropped (and written again from scratch at the first new key); lines that are not a key are skipped, and so is a
// last line without its newline (cut off while it was written: "0x0c2c4" cut to "0x0c2" would be another key).
constexpr const char* kLearnedListName = "vulkan_pipelines.txt";
constexpr const char* kLearnedListHeader = "Project Zero Vulkan pipelines, key layout ";

struct LearnedList {
  // missing (or empty), ok, dropped (the first line is not the header of this key layout: an older layout, or not such
  // a file), unreadable (it exists but cannot be read)
  enum class Status { missing, ok, dropped, unreadable };
  Status status = Status::missing;
  std::vector<uint32_t> keys;     // in file order, each once
  int bad_lines = 0;              // lines skipped (not a key, a key of more than kPipelineKeyBits bits, cut off)
  bool ends_with_newline = true;  // false: the last line was cut off (skipped; removed when keys are added)
};
LearnedList load_learned_list(const std::string& path);
// Adds keys to the file: appends them (fresh = false; `ends_with_newline` as loaded: a cut-off last line is removed
// first, so that it cannot become a line of its own) or writes the file anew with the header and the keys (fresh =
// true: it was missing, unreadable or of another layout). False with a message in `error` if the file cannot be
// written.
bool write_learned_keys(const std::string& path, const std::vector<uint32_t>& keys, bool fresh, bool ends_with_newline,
                        std::string& error);

}  // namespace fzgx::render::vk
