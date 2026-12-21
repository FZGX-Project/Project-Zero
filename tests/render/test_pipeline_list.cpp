// The Vulkan backend's pipeline keys, the slots of its clear pipelines and its learned pipeline list
// (src/render/vulkan/vk_pipelines.h, docs/RENDERER.md "Pipelines"); no GPU needed.
// Usage: test_pipeline_list <scratch folder> (made, emptied).
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "vulkan/vk_pipelines.h"

namespace fs = std::filesystem;
using namespace fzgx::render;
using namespace fzgx::render::vk;

static int checks = 0, failures = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    checks++;                                                     \
    if (!(cond)) {                                                \
      failures++;                                                 \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                             \
  } while (0)

static std::string utf8(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

static void write_text(const fs::path& p, const std::string& text) {
  FILE* f = nullptr;
#ifdef _WIN32
  f = _wfopen(p.c_str(), L"wb");
#else
  f = std::fopen(p.c_str(), "wb");
#endif
  if (!f) return;
  std::fwrite(text.data(), 1, text.size(), f);
  std::fclose(f);
}

static std::string read_text(const fs::path& p) {
  FILE* f = nullptr;
#ifdef _WIN32
  f = _wfopen(p.c_str(), L"rb");
#else
  f = std::fopen(p.c_str(), "rb");
#endif
  std::string s;
  if (!f) return s;
  char buf[1024];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
  std::fclose(f);
  return s;
}

static std::string header() { return std::string(kLearnedListHeader) + std::to_string(kPipelineKeyLayout); }

// Every pipeline state the key holds survives the key; different states get different keys; no key is too wide.
static void test_keys() {
  std::set<uint32_t> keys;
  bool all_ok = true;
  for (int topo = 0; topo < 3; topo++)
    for (int type = 0; type < 4; type++)
      for (int src = 0; src < 8; src++)
        for (int dst = 0; dst < 8; dst++)
          for (int lop = 0; lop < 16; lop++)
            for (int flags = 0; flags < 16; flags++) {
              RasterState rs;
              rs.topology = (Topology)topo;
              rs.blend_type = (uint8_t)type;
              rs.blend_src = (uint8_t)src;
              rs.blend_dst = (uint8_t)dst;
              rs.logic_op = (uint8_t)lop;
              rs.color_update = (flags & 1) != 0;
              rs.alpha_update = (flags & 2) != 0;
              rs.dst_alpha = (flags & 4) != 0;
              rs.z_texture = (flags & 8) != 0;
              rs.cull = (uint8_t)(flags & 3);  // dynamic state: not in the key
              rs.z_func = (uint8_t)lop & 7;
              const uint32_t k = pipeline_key(rs);
              const RasterState back = pipeline_key_state(k);
              bool ok = k < kPipelineKeyCount && pipeline_key(back) == k && back.topology == rs.topology &&
                        back.blend_type == rs.blend_type && back.color_update == rs.color_update &&
                        back.alpha_update == rs.alpha_update && back.dst_alpha == rs.dst_alpha &&
                        back.z_texture == rs.z_texture;
              if (type == 1)
                ok = ok && back.blend_src == rs.blend_src && back.blend_dst == rs.blend_dst;  // GX_BM_BLEND
              if (type == 2) ok = ok && back.logic_op == rs.logic_op;                         // GX_BM_LOGIC
              if (!ok && all_ok)
                std::printf("FAIL key round trip: state %d %d %d %d %d %d -> %05x\n", topo, type, src, dst, lop, flags,
                            k);
              all_ok = all_ok && ok;
              keys.insert(k);
            }
  CHECK(all_ok);
  // 3 topologies x (no blending, 64 blend factor pairs, 16 logic ops, subtract) x 16 flag combinations
  CHECK(keys.size() == 3u * (1u + 64u + 16u + 1u) * 16u);
#ifdef __APPLE__
  // macOS: the draws whose alpha test can drop pixels have pipelines of their own, with the other systems' keys
  RasterState keeps, drops;
  drops.alpha_test = true;
  CHECK(pipeline_key(keeps) == (pipeline_key(drops) | kKeepsAllPixels));
  CHECK(!pipeline_key_state(pipeline_key(keeps)).alpha_test && pipeline_key_state(pipeline_key(drops)).alpha_test);
#endif
  // the clear pipelines' slots follow the keys, one per write mask
  for (uint32_t mask = 0; mask < kClearMaskCount; mask++) {
    CHECK(clear_pipeline_slot(mask) == kPipelineKeyCount + mask);
    CHECK(clear_pipeline_slot(mask) < kPipelineSlots);
  }
}

static void test_list(const fs::path& dir) {
  const fs::path file = dir / kLearnedListName;
  const std::string path = utf8(file);
  std::string error;

  // missing
  LearnedList l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::missing);
  CHECK(l.keys.empty());

  // written anew, loaded
  CHECK(write_learned_keys(path, {0x00004, 0x0c011}, true, true, error));
  CHECK(read_text(file).rfind(header() + "\n", 0) == 0);  // the first line: the header with the key layout
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::ok);
  CHECK((l.keys == std::vector<uint32_t>{0x00004, 0x0c011}));
  CHECK(l.bad_lines == 0);
  CHECK(l.ends_with_newline);

  // added: appended, a key already there is loaded once
  CHECK(write_learned_keys(path, {0x0c011, 0x3ffff}, false, l.ends_with_newline, error));
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::ok);
  CHECK((l.keys == std::vector<uint32_t>{0x00004, 0x0c011, 0x3ffff}));

  // another key layout: dropped, then written anew with this layout's header
  write_text(file, std::string(kLearnedListHeader) + std::to_string(kPipelineKeyLayout + 1) + "\n0x00004\n0x0c011\n");
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::dropped);
  CHECK(l.keys.empty());
  CHECK(write_learned_keys(path, {0x0c022}, true, l.ends_with_newline, error));
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::ok);
  CHECK((l.keys == std::vector<uint32_t>{0x0c022}));

  // not such a file at all: dropped
  write_text(file, std::string("\x89PNG\r\n\x1a\n\0\0\0", 11));
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::dropped);
  CHECK(l.keys.empty());

  // a damaged list: the keys are read, the rest is skipped; a last line without its newline was cut off while it was
  // written ("0x0c0" of "0x0c0c4"): skipped, not read as key 0x000c0, and removed before new keys are added
  write_text(file, header() + "\r\n# a comment\r\n0x0c003\r\n\r\ngarbage\n0x80000\n0xZZ\n  0x0c001  \nC002\n" +
                       std::string("\x01\x02\n", 3) + "0x123456789\n0x0c0");
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::ok);
  CHECK((l.keys == std::vector<uint32_t>{0x0c003, 0x0c001, 0x0c002}));
  CHECK(l.bad_lines == 6);
  CHECK(!l.ends_with_newline);
  CHECK(write_learned_keys(path, {0x00008}, false, l.ends_with_newline, error));
  l = load_learned_list(path);
  CHECK((l.keys == std::vector<uint32_t>{0x0c003, 0x0c001, 0x0c002, 0x00008}));
  CHECK(l.bad_lines == 5);
  CHECK(l.ends_with_newline);
  CHECK(read_text(file).find("0x123456789\n0x00008\n") != std::string::npos);  // the cut-off line is gone
  // a cut-off key that is a valid key of its own is skipped too ("0x0c2c4" cut to "0x0c2")
  write_text(file, header() + "\n0x0c044\n0x0c2");
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::ok);
  CHECK((l.keys == std::vector<uint32_t>{0x0c044}));
  CHECK(l.bad_lines == 1 && !l.ends_with_newline);
  // the header itself cut off: not a list of this layout (written anew at the first key)
  write_text(file, header().substr(0, 20));
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::dropped);
  CHECK(l.keys.empty());

  // empty: as missing
  write_text(file, "");
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::missing);

  // a folder where the file should be: cannot be read or written (an error, no crash)
  fs::remove(file);
  fs::create_directories(file);
  l = load_learned_list(path);
  CHECK(l.status == LearnedList::Status::unreadable || l.status == LearnedList::Status::missing);
  CHECK(l.keys.empty());
  error.clear();
  CHECK(!write_learned_keys(path, {0x00004}, true, true, error));
  CHECK(!error.empty());
  fs::remove(file);

  // a save folder with a name outside ASCII
  const fs::path other = dir / fs::path(u8"später セーブ");
  fs::create_directories(other);
  const std::string other_path = utf8(other / kLearnedListName);
  CHECK(write_learned_keys(other_path, {0x0c044}, true, true, error));
  l = load_learned_list(other_path);
  CHECK(l.status == LearnedList::Status::ok);
  CHECK((l.keys == std::vector<uint32_t>{0x0c044}));
}

int main(int argc, char** argv) {
  const fs::path dir = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "fzgx_test_pipeline_list";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  test_keys();
  test_list(dir);
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
