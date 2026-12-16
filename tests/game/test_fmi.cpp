// ".fmi" machine information file converter test (src/game/main/fmi_file.c).
//
// Always: a synthetic file (made here, no game data) with burners, parts and names, a short file and an empty one.
// With FZGX_DATA=<extracted data folder>: every .fmi file of the disc, loose (files/vehicle_parts/*.fmi) and inside
// the archives (*.arc, *.arc.lz: vehicle/<name>_e.arc.lz, vehicle_sel.arc.lz, ...), is converted and compared with
// an independent reading of the big-endian bytes; the layout facts the converter relies on are checked too (record
// counts within the records, unused records zero, part names inside the file).
// Without FZGX_DATA the data part is skipped (exit code 77 after the synthetic part passed).
#include <cmath>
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
#include "main/fmi_file.h"
}

namespace {

int g_failures = 0;
std::string g_ctx;

#define CHECK(cond)                                                                   \
  do {                                                                                \
    if (!(cond)) {                                                                    \
      std::printf("FAIL %s:%d: %s [%s]\n", __FILE__, __LINE__, #cond, g_ctx.c_str()); \
      g_failures++;                                                                   \
    }                                                                                 \
  } while (0)

uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
float bef(const uint8_t* p) {
  const uint32_t u = be32(p);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
void put32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
  b[off] = (uint8_t)(v >> 24);
  b[off + 1] = (uint8_t)(v >> 16);
  b[off + 2] = (uint8_t)(v >> 8);
  b[off + 3] = (uint8_t)v;
}
void putf(std::vector<uint8_t>& b, size_t off, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  put32(b, off, u);
}
bool same_f(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
bool same_vec(const Vec& v, const uint8_t* p) {
  return same_f(v.x, bef(p)) && same_f(v.y, bef(p + 4)) && same_f(v.z, bef(p + 8));
}

bool ends_with(const std::string& s, const char* suffix) {
  const size_t n = std::strlen(suffix);
  return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

// Compares the converted file with an independent reading of the bytes (the console's buffer: the file, then 0).
void check_converted(const MachineFmi& fmi, const std::vector<uint8_t>& file) {
  std::vector<uint8_t> b(FMI_FILE_SIZE, 0);
  std::memcpy(b.data(), file.data(), std::min<size_t>(file.size(), FMI_FILE_SIZE));
  CHECK(std::memcmp(fmi.unused_000, &b[0], 2) == 0);
  CHECK(fmi.part_num == (int8_t)b[2]);
  CHECK(fmi.burner_num == (int8_t)b[3]);
  CHECK(std::memcmp(fmi.unused_004, &b[4], 0x3C) == 0);
  for (int i = 0; i < FMI_BURNER_NUM; i++) {
    const uint8_t* r = &b[0x40 + i * 0x38];
    const FmiBurner& br = fmi.burners[i];
    CHECK(br.kind == (int8_t)r[0] && std::memcmp(br.unused_01, r + 1, 3) == 0);
    CHECK(same_vec(br.offset, r + 0x04) && same_vec(br.dir, r + 0x10) && same_f(br.size, bef(r + 0x1C)));
    CHECK(same_vec(br.color, r + 0x20) && same_vec(br.boost_color, r + 0x2C));
  }
  for (int i = 0; i < FMI_PART_NUM; i++) {
    const uint8_t* r = &b[0x200 + i * 0x14];
    const FmiPart& pt = fmi.parts[i];
    CHECK(pt.unused_00 == be32(r) && pt.name == be32(r + 4) && same_vec(pt.pos, r + 8));
  }
  CHECK(std::memcmp(fmi.names, &b[0x2A0], FMI_NAMES_SIZE) == 0);
}

struct Stats {
  uint64_t files = 0, parts = 0, burners = 0;
  int max_parts = 0, max_burners = 0;
  size_t min_size = SIZE_MAX, max_size = 0;
};

// A .fmi file of the disc: converted, compared, and the layout facts checked.
void check_file(const std::string& name, const std::vector<uint8_t>& file, Stats& st) {
  g_ctx = name;
  MachineFmi fmi;
  std::memset(&fmi, 0xCD, sizeof(fmi));
  fmi_file_convert(&fmi, file.data(), (u32)file.size());
  check_converted(fmi, file);
  st.files++;
  st.min_size = std::min(st.min_size, file.size());
  st.max_size = std::max(st.max_size, file.size());
  // the fixed records fit, the names follow them and fit the console's buffer
  CHECK(file.size() >= 0x2A0 && file.size() <= FMI_FILE_SIZE);
  if (file.size() < 0x2A0) return;
  CHECK(fmi.part_num >= 0 && fmi.part_num <= FMI_PART_NUM);
  CHECK(fmi.burner_num >= 0 && fmi.burner_num <= FMI_BURNER_NUM);
  st.parts += fmi.part_num;
  st.burners += fmi.burner_num;
  st.max_parts = std::max<int>(st.max_parts, fmi.part_num);
  st.max_burners = std::max<int>(st.max_burners, fmi.burner_num);
  for (int i = 0; i < FMI_BURNER_NUM; i++) {
    const FmiBurner& br = fmi.burners[i];
    const uint8_t* r = &file[0x40 + i * 0x38];
    if (i < fmi.burner_num) {
      CHECK(br.kind == 0);  // the only kind with functions (burner.c BURNER_KIND_FLAME)
      CHECK(br.unused_01[0] == 0 && br.unused_01[1] == 0 && br.unused_01[2] == 0);
      CHECK(std::isfinite(br.size) && br.size > 0.0f);
    } else {
      bool zero = true;
      for (int k = 0; k < 0x38; k++) zero = zero && r[k] == 0;
      CHECK(zero);
    }
  }
  for (int i = 0; i < FMI_PART_NUM; i++) {
    const FmiPart& pt = fmi.parts[i];
    if (i < fmi.part_num) {
      CHECK(pt.unused_00 == 0);
      CHECK(0x2A0 + pt.name < file.size());
      if (0x2A0 + pt.name < file.size()) {
        CHECK(std::memchr(&fmi.names[pt.name], 0, FMI_NAMES_SIZE - pt.name) != nullptr);
        CHECK(fmi.names[pt.name] != 0);
      }
      CHECK(std::isfinite(pt.pos.x) && std::isfinite(pt.pos.y) && std::isfinite(pt.pos.z));
    } else {
      bool zero = true;
      for (int k = 0; k < 0x14; k++) zero = zero && file[0x200 + i * 0x14 + k] == 0;
      CHECK(zero);
    }
  }
  // the bodies of custom machines: part 0 is where the booster sits, part 1 where the cockpit sits
  const std::string base = std::filesystem::path(name).filename().string();
  if (base.rfind("parts_bdy", 0) == 0) {
    CHECK(fmi.part_num == 2);
    CHECK(std::strncmp(&fmi.names[fmi.parts[0].name], "booster", 7) == 0);
    CHECK(std::strncmp(&fmi.names[fmi.parts[1].name], "cockpit", 7) == 0);
  }
  if (base.rfind("parts_bst", 0) == 0) {
    CHECK(fmi.burner_num >= 1 && fmi.part_num == 0);
  }
}

// The .fmi files of a U8 archive (the format of the console's ARC library).
void check_archive(const std::string& name, const std::vector<uint8_t>& arc, Stats& st) {
  g_ctx = name;
  CHECK(arc.size() >= 0x20 && be32(&arc[0]) == 0x55AA382D);
  if (arc.size() < 0x20 || be32(&arc[0]) != 0x55AA382D) return;
  const uint32_t root = be32(&arc[4]);
  const uint32_t node_num = be32(&arc[root + 8]);
  const size_t strings = root + (size_t)node_num * 12;
  CHECK(strings <= arc.size());
  if (strings > arc.size()) return;
  for (uint32_t i = 1; i < node_num; i++) {
    const uint8_t* node = &arc[root + i * 12];
    if ((node[0]) != 0) continue;  // a directory
    const std::string node_name = reinterpret_cast<const char*>(&arc[strings + (be32(node) & 0xFFFFFF)]);
    if (!ends_with(node_name, ".fmi")) continue;
    const uint32_t off = be32(node + 4), len = be32(node + 8);
    CHECK((uint64_t)off + len <= arc.size());
    if ((uint64_t)off + len > arc.size()) continue;
    check_file(name + ":" + node_name, std::vector<uint8_t>(arc.begin() + off, arc.begin() + off + len), st);
  }
}

void test_synthetic() {
  std::vector<uint8_t> f(0x2A0 + 18, 0);
  f[2] = 2;  // parts
  f[3] = 1;  // burners
  f[4] = 0x12;
  f[0x3F] = 0x34;
  // burner 0
  f[0x40] = 1;
  putf(f, 0x44, -0.25f);
  putf(f, 0x48, 0.375f);
  putf(f, 0x4C, 2.2f);
  putf(f, 0x58, 9.0f);
  putf(f, 0x5C, 14.0f);
  putf(f, 0x60, 153.0f);
  putf(f, 0x74, 204.0f);
  // parts 0 and 1, names "booster" and "cockpit"
  put32(f, 0x204, 0);
  putf(f, 0x208, 0.5f);
  putf(f, 0x20C, -1.0f);
  putf(f, 0x210, 3.0f);
  put32(f, 0x218, 8);
  putf(f, 0x21C, 0.125f);
  std::memcpy(&f[0x2A0], "booster\0cockpit\0", 16);

  g_ctx = "synthetic";
  MachineFmi fmi;
  std::memset(&fmi, 0xCD, sizeof(fmi));
  fmi_file_convert(&fmi, f.data(), (u32)f.size());
  check_converted(fmi, f);
  CHECK(fmi.part_num == 2 && fmi.burner_num == 1);
  CHECK(fmi.unused_004[0] == 0x12 && fmi.unused_004[0x3B] == 0x34);
  CHECK(fmi.burners[0].kind == 1);
  CHECK(fmi.burners[0].offset.x == -0.25f && fmi.burners[0].offset.y == 0.375f && fmi.burners[0].offset.z == 2.2f);
  CHECK(fmi.burners[0].dir.x == 0.0f && fmi.burners[0].dir.z == 9.0f && fmi.burners[0].size == 14.0f);
  CHECK(fmi.burners[0].color.x == 153.0f && fmi.burners[0].boost_color.z == 204.0f);
  CHECK(fmi.parts[0].pos.x == 0.5f && fmi.parts[0].pos.y == -1.0f && fmi.parts[0].pos.z == 3.0f);
  CHECK(fmi.parts[1].name == 8 && fmi.parts[1].pos.x == 0.125f);
  CHECK(std::strcmp(&fmi.names[fmi.parts[0].name], "booster") == 0);
  CHECK(std::strcmp(&fmi.names[fmi.parts[1].name], "cockpit") == 0);
  CHECK(fmi.names[FMI_NAMES_SIZE - 1] == 0);  // after the file's end: 0

  // a short file: the missing bytes are 0
  g_ctx = "short";
  std::memset(&fmi, 0xCD, sizeof(fmi));
  fmi_file_convert(&fmi, f.data(), 4);
  CHECK(fmi.part_num == 2 && fmi.burner_num == 1 && fmi.unused_004[0] == 0);
  CHECK(fmi.burners[0].kind == 0 && fmi.burners[0].size == 0.0f && fmi.parts[0].pos.x == 0.0f);

  // nothing
  g_ctx = "empty";
  std::memset(&fmi, 0xCD, sizeof(fmi));
  fmi_file_convert(&fmi, f.data(), 0);
  CHECK(fmi.part_num == 0 && fmi.burner_num == 0 && fmi.names[0] == 0);

  // a longer buffer than the console's: the bytes after FMI_FILE_SIZE are ignored
  g_ctx = "long";
  std::vector<uint8_t> big(FMI_FILE_SIZE + 64, 0xEE);
  std::memcpy(big.data(), f.data(), f.size());
  fmi_file_convert(&fmi, big.data(), (u32)big.size());
  CHECK(fmi.part_num == 2 && (uint8_t)fmi.names[FMI_NAMES_SIZE - 1] == 0xEE);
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
  if (data == nullptr || !std::filesystem::is_directory(std::filesystem::path(data) / "files" / "vehicle_parts")) {
    std::printf("FZGX_DATA not set to a data folder: test of the disc's .fmi files skipped\n");
    return 77;
  }
  const std::filesystem::path files = std::filesystem::path(data) / "files";
  Stats loose, archived;
  uint64_t archives = 0;
  std::vector<uint8_t> buf, arc;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(files)) {
    if (!entry.is_regular_file()) continue;
    const std::string rel = std::filesystem::relative(entry.path(), files).generic_string();
    if (ends_with(rel, ".fmi")) {
      CHECK(read_file(entry.path(), buf));
      check_file(rel, buf, loose);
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
    std::printf("%s: %llu files (%zu..%zu bytes), %llu parts (at most %d), %llu burners (at most %d)\n", what,
                (unsigned long long)st.files, st.files ? st.min_size : 0, st.max_size, (unsigned long long)st.parts,
                st.max_parts, (unsigned long long)st.burners, st.max_burners);
  }
  std::printf("%llu archives searched\n", (unsigned long long)archives);
  g_ctx = "totals";
  CHECK(loose.files == 75);     // 25 bodies, 25 cockpits, 25 boosters
  CHECK(archived.files >= 41);  // a file per machine (and its copies in other archives)
  if (g_failures != 0) {
    std::printf("%d failures\n", g_failures);
    return 1;
  }
  std::printf("ok\n");
  return 0;
}
