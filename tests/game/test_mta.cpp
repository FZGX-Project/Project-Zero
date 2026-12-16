// ".mta" motion file converter test (src/game/main/mta_file.c).
//
// Always: a synthetic file (made here, no game data) with a motion that announces more bones than it holds and
// one that the console would read past the end of the file, plus malformed files.
// With FZGX_DATA=<extracted data folder>: every motion file of the disc, loose (files/motion/*.mta) and inside the
// archives (*.arc, *.arc.lz), is measured, converted and compared with an independent reading that walks the file
// the way the console does (main_rel 0x4270C: bone after bone, channel after channel with a running pointer).
// Without FZGX_DATA the data part is skipped (exit code 77 after the synthetic part passed).
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "avlz.h"

extern "C" {
#include "main/mta_file.h"
}

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                   \
  do {                                                                                \
    if (!(cond)) {                                                                    \
      std::printf("FAIL %s:%d: %s [%s]\n", __FILE__, __LINE__, #cond, g_ctx.c_str()); \
      g_failures++;                                                                   \
    }                                                                                 \
  } while (0)

std::string g_ctx;

uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
uint32_t f32_bits(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  return u;
}

// An 8-aligned buffer for the native list.
struct Block {
  std::vector<uint64_t> words;
  uint8_t* data(size_t bytes) {
    words.assign(bytes / 8 + 2, 0xCDCDCDCDCDCDCDCDull);
    return reinterpret_cast<uint8_t*>(words.data());
  }
};

struct Stats {
  uint64_t files = 0, motions = 0, bones = 0, keys = 0, clipped = 0, file_bytes = 0, native_bytes = 0;
};

template <typename T>
bool inside(const T* p, size_t n, const uint8_t* block, size_t size) {
  const uint8_t* b = reinterpret_cast<const uint8_t*>(p);
  return b >= block && b + n * sizeof(T) <= block + size;
}

// Measures and converts `file` and compares the result with the console's reading of the file.
void check_file(const std::string& name, const std::vector<uint8_t>& file, Stats& st, bool verbose_clips) {
  g_ctx = name;
  const uint32_t size = (uint32_t)file.size();
  MtaFileInfo info;
  const uint32_t native_size = mta_file_measure(file.data(), size, &info);
  CHECK(native_size != 0);
  if (native_size == 0) return;
  CHECK(info.native_size == native_size);

  Block blk;
  uint8_t* dst = blk.data(native_size);
  CHECK(mta_file_build(dst, native_size - 8, file.data(), size) == nullptr);  // too small
  CHECK(mta_file_build(dst + 4, native_size, file.data(), size) == nullptr);  // misaligned
  const MotNameList* list = mta_file_build(dst, native_size, file.data(), size);
  CHECK(list != nullptr);
  if (list == nullptr) return;

  const uint32_t count = be32(&file[0]);
  CHECK(list->count == count);
  CHECK((list->count & MOT_NAME_LIST_RELOCATED) == 0);
  CHECK(list->heap == -1);
  CHECK(info.motion_num == count);

  // names
  const char* fnames = reinterpret_cast<const char*>(file.data() + be32(&file[4]));
  const char* nnames = list->names;
  uint32_t names_size = 0;
  for (uint32_t i = 0; i < count; i++) {
    const size_t len = std::strlen(fnames + names_size);
    CHECK(inside(nnames + names_size, len + 1, dst, native_size));
    CHECK(std::strcmp(fnames + names_size, nnames + names_size) == 0);
    names_size += (uint32_t)len + 1;
  }
  CHECK(info.names_size == names_size);
  if (count != 0) CHECK(inside(list->motions, count, dst, native_size));

  uint64_t bones_total = 0, chans_total = 0, keys_total = 0, clipped_total = 0;
  for (uint32_t m = 0; m < count && g_failures < 50; m++) {
    const uint32_t off = be32(&file[8 + 4 * m]);
    const MotMotion& mo = list->motions[m];
    CHECK(mo.frame_num == be16(&file[off]));
    CHECK(mo.bone_num == be16(&file[off + 2]));
    bones_total += mo.bone_num;
    if (mo.bone_num != 0) CHECK(inside(mo.bones, mo.bone_num, dst, native_size));
    // the console's reading: a running pointer from the motion header on
    uint64_t p = off + 4;
    bool out = false;  // the console has read past the end of the file
    for (uint32_t b = 0; b < mo.bone_num; b++) {
      const MotMotionBone& nb = mo.bones[b];
      if (out || p + 4 > size) {
        out = true;
        CHECK(nb.mask == 0 && nb.chans == nullptr);
        continue;
      }
      const uint16_t mask = be16(&file[p]);
      const uint16_t unused_2 = be16(&file[p + 2]);
      p += 4;
      CHECK(nb.unused_2 == unused_2);
      const MotChannel* nc = nb.chans;
      uint16_t expect_mask = mask;
      for (int ch = 0; ch < MOT_MTA_CH_NUM; ch++) {
        if (!(mask & (1u << ch))) continue;
        uint32_t kn = 0;
        if (!out) {
          if (p + 4 > size) {
            out = true;
          } else {
            kn = be16(&file[p]);
            if (p + 4 + 16ull * kn > size) out = true;
          }
        }
        if (out) {
          expect_mask &= (uint16_t)~(1u << ch);
          continue;
        }
        CHECK(nc != nullptr && inside(nc, 1, dst, native_size));
        if (nc == nullptr) break;
        CHECK(nc->key_num == kn);
        CHECK(nc->unused_2 == be16(&file[p + 2]));
        if (kn != 0) CHECK(inside(nc->keys, kn, dst, native_size));
        for (uint32_t k = 0; k < kn; k++) {
          const uint8_t* fk = &file[p + 4 + 16 * k];
          const MotKey& key = nc->keys[k];
          CHECK(key.flags == be16(fk) && key.frame == be16(fk + 2));
          CHECK(f32_bits(key.value) == be32(fk + 4) && f32_bits(key.tan_in) == be32(fk + 8) &&
                f32_bits(key.tan_out) == be32(fk + 12));
        }
        chans_total++;
        keys_total += kn;
        nc++;
        p += 4 + 16ull * kn;
      }
      CHECK(nb.mask == expect_mask);
      if ((expect_mask & 0x1FF) == 0) CHECK(nb.chans == nullptr);
    }
    if (out) {
      clipped_total++;
      if (verbose_clips) {
        const char* mname = list->names;
        for (uint32_t i = 0; i < m; i++) mname += std::strlen(mname) + 1;
        std::printf("  %s: motion %u \"%s\" (%u bones) is read past the end of the file by the console\n", name.c_str(),
                    m, mname, mo.bone_num);
      }
    }
  }
  CHECK(info.bone_num == bones_total);
  CHECK(info.chan_num == chans_total);
  CHECK(info.key_num == keys_total);
  CHECK(info.clipped_motions == clipped_total);
  // nothing in the list points into the file
  CHECK(!(reinterpret_cast<const uint8_t*>(list->names) >= file.data() &&
          reinterpret_cast<const uint8_t*>(list->names) < file.data() + size));
  st.files++;
  st.motions += count;
  st.bones += bones_total;
  st.keys += keys_total;
  st.clipped += clipped_total;
  st.file_bytes += size;
  st.native_bytes += native_size;
}

// ---- synthetic files ------------------------------------------------------------------------------

struct Writer {
  std::vector<uint8_t> d;
  void u16(uint16_t v) { d.push_back((uint8_t)(v >> 8)), d.push_back((uint8_t)v); }
  void u32(uint32_t v) { u16((uint16_t)(v >> 16)), u16((uint16_t)v); }
  void f32(float f) { u32(f32_bits(f)); }
  void put32(size_t at, uint32_t v) {
    d[at] = (uint8_t)(v >> 24), d[at + 1] = (uint8_t)(v >> 16), d[at + 2] = (uint8_t)(v >> 8), d[at + 3] = (uint8_t)v;
  }
  void key(uint16_t flags, uint16_t frame, float v, float ti, float to) {
    u16(flags), u16(frame), f32(v), f32(ti), f32(to);
  }
};

void test_synthetic() {
  // motions in file order: 0, 3, 1, 2, then the names
  Writer w;
  w.u32(4);  // count
  w.u32(0);  // names (patched)
  w.u32(0), w.u32(0), w.u32(0), w.u32(0);
  // motion 0: 20 frames, 2 bones
  w.put32(8, (uint32_t)w.d.size());
  w.u16(20), w.u16(2);
  w.u16(0x0009), w.u16(0);  // bone 0: scale x, rotation x
  w.u16(2), w.u16(0);
  w.key(0, 0, 1.0f, 0.0f, 0.5f), w.key(1, 19, 2.0f, 0.25f, 0.0f);
  w.u16(1), w.u16(0);
  w.key(2, 0, -3.5f, 0.0f, 0.0f);
  w.u16(0x0000), w.u16(7);  // bone 1: nothing
  // motion 3: 9 frames, 2 bones; the first channel claims more keys than the file holds
  w.put32(20, (uint32_t)w.d.size());
  w.u16(9), w.u16(2);
  w.u16(0x0001), w.u16(0);
  w.u16(0x7FFF), w.u16(0);
  // motion 1: announces 3 bones but holds one (empty) bone header: the console reads bones 1 and 2 from motion 2
  w.put32(12, (uint32_t)w.d.size());
  w.u16(5), w.u16(3);
  w.u16(0), w.u16(0);
  // motion 2: 7 frames, 1 bone (scale x, one key)
  w.put32(16, (uint32_t)w.d.size());
  w.u16(7), w.u16(1);       // motion 1's bone 1: mask 7 (scale x, y, z), unused_2 1
  w.u16(0x0001), w.u16(0);  // ... its scale x channel: 1 key, made of the next 16 bytes
  w.u16(1), w.u16(0);
  w.key(0, 0, 4.0f, 0, 0);  // ... its scale y channel: the last 4 bytes (no keys); scale z: the names ("WA" keys)
  // names
  w.put32(4, (uint32_t)w.d.size());
  for (const char* s : {"WALK", "SHORT", "LONG", "CUT"}) w.d.insert(w.d.end(), s, s + std::strlen(s) + 1);
  while (w.d.size() % 32) w.d.push_back(0);

  Stats st;
  check_file("synthetic", w.d, st, true);
  MtaFileInfo info;
  g_ctx = "synthetic";
  CHECK(mta_file_measure(w.d.data(), (uint32_t)w.d.size(), &info) != 0);
  CHECK(info.clipped_motions == 2);  // motions 1 and 3

  Block blk;
  const MotNameList* list =
      mta_file_build(blk.data(info.native_size), info.native_size, w.d.data(), (uint32_t)w.d.size());
  CHECK(list != nullptr);
  if (list != nullptr) {
    const MotMotion& m0 = list->motions[0];
    CHECK(m0.frame_num == 20 && m0.bone_num == 2);
    CHECK(m0.bones[0].mask == 9 && m0.bones[0].chans[0].key_num == 2 && m0.bones[0].chans[1].key_num == 1);
    CHECK(m0.bones[0].chans[0].keys[1].frame == 19 && m0.bones[0].chans[0].keys[1].value == 2.0f &&
          m0.bones[0].chans[0].keys[1].tan_in == 0.25f && m0.bones[0].chans[0].keys[1].flags == 1);
    CHECK(m0.bones[0].chans[1].keys[0].value == -3.5f && m0.bones[0].chans[1].keys[0].flags == 2);
    CHECK(m0.bones[1].mask == 0 && m0.bones[1].unused_2 == 7 && m0.bones[1].chans == nullptr);
    const MotMotion& m1 = list->motions[1];
    CHECK(m1.frame_num == 5 && m1.bone_num == 3 && m1.bones[0].mask == 0);
    CHECK(m1.bones[1].mask == 3 && m1.bones[1].unused_2 == 1);  // motion 2's header; scale z dropped (past the end)
    CHECK(m1.bones[1].chans[0].key_num == 1 && m1.bones[1].chans[0].keys[0].flags == 1 &&
          m1.bones[1].chans[0].keys[0].value == 0.0f && m1.bones[1].chans[0].keys[0].tan_in == 4.0f);
    CHECK(m1.bones[1].chans[1].key_num == 0);
    CHECK(m1.bones[2].mask == 0 && m1.bones[2].chans == nullptr);  // read past the end: no keys
    const MotMotion& m2 = list->motions[2];
    CHECK(m2.frame_num == 7 && m2.bone_num == 1 && m2.bones[0].mask == 1);
    CHECK(m2.bones[0].chans[0].key_num == 1 && m2.bones[0].chans[0].keys[0].value == 4.0f);
    const MotMotion& m3 = list->motions[3];
    CHECK(m3.frame_num == 9 && m3.bone_num == 2 && m3.bones[0].mask == 0 && m3.bones[0].chans == nullptr);
    CHECK(m3.bones[1].mask == 0);
    CHECK(std::strcmp(list->names, "WALK") == 0 && std::strcmp(list->names + 16, "CUT") == 0);
  }

  // malformed files
  g_ctx = "malformed";
  std::vector<uint8_t> bad = w.d;
  CHECK(mta_file_measure(bad.data(), 4, nullptr) == 0);  // no header
  bad[0] = 0x7F;                                         // count beyond the file
  CHECK(mta_file_measure(bad.data(), (uint32_t)bad.size(), nullptr) == 0);
  bad = w.d;
  bad[0] = 0x80;  // the relocated flag
  CHECK(mta_file_measure(bad.data(), (uint32_t)bad.size(), nullptr) == 0);
  {
    Writer b;
    b.d = w.d;
    b.put32(4, (uint32_t)b.d.size() + 1);  // names beyond the file
    CHECK(mta_file_measure(b.d.data(), (uint32_t)b.d.size(), nullptr) == 0);
    b.d = w.d;
    b.put32(12, (uint32_t)b.d.size() - 2);  // a motion header beyond the file
    CHECK(mta_file_measure(b.d.data(), (uint32_t)b.d.size(), nullptr) == 0);
    b.d = w.d;
    const uint32_t names = be32(&b.d[4]);
    for (size_t i = names; i < b.d.size(); i++) b.d[i] = 'A';  // names without terminators
    CHECK(mta_file_measure(b.d.data(), (uint32_t)b.d.size(), nullptr) == 0);
    Block blk2;
    CHECK(mta_file_build(blk2.data(4096), 4096, b.d.data(), (uint32_t)b.d.size()) == nullptr);
  }
  // no destination
  {
    g_ctx = "no destination";
    CHECK(mta_file_build(nullptr, 1u << 20, w.d.data(), (uint32_t)w.d.size()) == nullptr);
  }
  // absurd sizes: `n` motions that all point at one motion announcing 0xFFFF bones (made of zero bytes, then past
  // the end of the file); above the 256 MB limit the file is given up after a few hundred motions
  for (const uint32_t n : {200u, 262144u}) {
    g_ctx = "absurd size " + std::to_string(n);
    Writer a;
    a.u32(n);
    a.u32(0);
    for (uint32_t i = 0; i < n; i++) a.u32(8 + 4 * n);
    a.u16(1), a.u16(0xFFFF);
    a.put32(4, (uint32_t)a.d.size());
    a.d.resize(a.d.size() + n, 0);  // n empty names, also read as empty bones
    MtaFileInfo ai;
    const auto t0 = std::chrono::steady_clock::now();
    const uint32_t need = mta_file_measure(a.d.data(), (uint32_t)a.d.size(), &ai);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (n == 200) {  // 200 * 0xFFFF bones: about 210 MB natively, under the limit
      CHECK(need != 0 && ai.bone_num == 200u * 0xFFFF && ai.chan_num == 0 && ai.clipped_motions == 200);
    } else {
      CHECK(need == 0);
      CHECK(secs < 5.0);
    }
  }
  // mutations of the synthetic file: every byte set to a few values; whatever is accepted must convert to the
  // console's reading and stay inside the native block
  {
    const uint8_t values[] = {0x00, 0x01, 0x07, 0x40, 0x7F, 0x80, 0xFF};
    Stats ms;
    for (size_t at = 0; at < w.d.size() && g_failures == 0; at++) {
      for (const uint8_t v : values) {
        std::vector<uint8_t> m = w.d;
        if (m[at] == v) continue;
        m[at] = v;
        g_ctx = "mutation " + std::to_string(at) + "=" + std::to_string(v);
        if (mta_file_measure(m.data(), (uint32_t)m.size(), nullptr) != 0) check_file(g_ctx, m, ms, false);
      }
    }
    // every prefix of the file (a truncated read)
    for (size_t len = 0; len < w.d.size() && g_failures == 0; len++) {
      std::vector<uint8_t> t(w.d.begin(), w.d.begin() + len);
      g_ctx = "truncated " + std::to_string(len);
      if (mta_file_measure(t.data(), (uint32_t)t.size(), nullptr) != 0) check_file(g_ctx, t, ms, false);
    }
    std::printf("mutated and truncated files: %llu accepted and checked\n", (unsigned long long)ms.files);
  }
  // an empty list
  {
    Writer e;
    e.u32(0), e.u32(8);
    MtaFileInfo ei;
    const uint32_t n = mta_file_measure(e.d.data(), (uint32_t)e.d.size(), &ei);
    CHECK(n != 0 && ei.motion_num == 0);
    Block blk3;
    const MotNameList* el = mta_file_build(blk3.data(n), n, e.d.data(), (uint32_t)e.d.size());
    CHECK(el != nullptr && el->count == 0 && el->motions == nullptr);
  }
}

// ---- the disc's files -----------------------------------------------------------------------------

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

bool ends_with(const std::string& s, const char* suffix) {
  const size_t n = std::strlen(suffix);
  return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

// The ".mta" files of a U8 archive (the format of the console's ARC library).
void check_archive(const std::string& name, const std::vector<uint8_t>& arc, Stats& st) {
  g_ctx = name;
  CHECK(arc.size() >= 0x20 && be32(&arc[0]) == 0x55AA382D);
  if (arc.size() < 0x20 || be32(&arc[0]) != 0x55AA382D) return;
  const uint32_t root = be32(&arc[4]);
  const uint32_t node_num = be32(&arc[root + 8]);
  const uint32_t strings = root + node_num * 12;
  CHECK(strings <= arc.size());
  if (strings > arc.size()) return;
  std::vector<std::pair<uint32_t, std::string>> dirs;  // (end node, path)
  for (uint32_t i = 1; i < node_num; i++) {
    const uint8_t* node = &arc[root + i * 12];
    while (!dirs.empty() && i >= dirs.back().first) dirs.pop_back();
    const std::string node_name = reinterpret_cast<const char*>(&arc[strings + (be32(node) & 0xFFFFFF)]);
    const std::string path = (dirs.empty() ? std::string() : dirs.back().second + "/") + node_name;
    if (node[0] == 1) {
      dirs.emplace_back(be32(node + 8), path);
    } else if (ends_with(node_name, ".mta")) {
      const uint32_t off = be32(node + 4), len = be32(node + 8);
      CHECK((uint64_t)off + len <= arc.size());
      if ((uint64_t)off + len > arc.size()) continue;
      check_file(name + ":" + path, std::vector<uint8_t>(arc.begin() + off, arc.begin() + off + len), st, false);
    }
  }
}

}  // namespace

int main() {
  test_synthetic();
  if (g_failures != 0) {
    std::printf("synthetic: %d failures\n", g_failures);
    return 1;
  }
  std::printf("synthetic files: ok\n");

  const char* data = std::getenv("FZGX_DATA");
  if (data == nullptr || !std::filesystem::is_directory(std::filesystem::path(data) / "files" / "motion")) {
    std::printf("FZGX_DATA not set to a data folder: test of the disc's motion files skipped\n");
    return 77;
  }
  const std::filesystem::path files = std::filesystem::path(data) / "files";
  Stats loose, archived;
  uint64_t archives = 0;
  std::vector<uint8_t> buf, arc;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(files)) {
    if (!entry.is_regular_file()) continue;
    const std::string rel = std::filesystem::relative(entry.path(), files).generic_string();
    if (ends_with(rel, ".mta")) {
      CHECK(read_file(entry.path(), buf));
      check_file(rel, buf, loose, true);
    } else if (ends_with(rel, ".arc") || ends_with(rel, ".arc.lz")) {
      CHECK(read_file(entry.path(), buf));
      g_ctx = rel;
      if (ends_with(rel, ".lz")) {
        CHECK(fzgx::avlz_decompress(buf.data(), buf.size(), arc));
      } else {
        arc = buf;
      }
      archives++;
      check_archive(rel, arc, archived);
    }
    if (g_failures >= 50) break;
  }
  for (const auto& [what, st] : {std::pair<const char*, const Stats&>{"loose", loose}, {"in archives", archived}}) {
    std::printf(
        "%s: %llu files, %llu motions, %llu bones, %llu keys, %llu motions read past the end of the file; "
        "%llu file bytes -> %llu native bytes\n",
        what, (unsigned long long)st.files, (unsigned long long)st.motions, (unsigned long long)st.bones,
        (unsigned long long)st.keys, (unsigned long long)st.clipped, (unsigned long long)st.file_bytes,
        (unsigned long long)st.native_bytes);
  }
  std::printf("%llu archives searched\n", (unsigned long long)archives);
  g_ctx = "totals";
  CHECK(loose.files > 0);
  CHECK(archived.files > 0);
  if (g_failures != 0) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("all motion files converted\n");
  return 0;
}
