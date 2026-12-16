// fzgx-tplview: decodes every texture of every TPL file under a directory (plain Nintendo TPL and
// the Amusement Vision variant, optionally AV-LZ compressed as .tpl.lz) to PNG files.
//
//   fzgx-tplview <extracted data/files> <output dir> [--mips] [--threads N]
//
// Output: <out>/<path with '/' replaced by '_'>_<index>.png (and _l<level> for --mips), plus
// <out>/index.csv with one row per texture.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "avlz.h"
#include "gx/texdecode.h"
#include "render.h"

namespace fs = std::filesystem;
using namespace fzgx::render;

namespace {

inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
inline uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }

struct TexInfo {
  uint32_t format = 0, offset = 0;
  int width = 0, height = 0, levels = 1;
  uint32_t tlut_format = 0, tlut_offset = 0, tlut_entries = 0;  // plain TPL palettes
};

// Plain TPL: magic 0x0020AF30, image count, image table offset; table entries (image header,
// palette header) offsets; image header: height, width, format, data offset, ... max LOD at +0x22.
bool parse_plain(const std::vector<uint8_t>& d, std::vector<TexInfo>& out) {
  if (d.size() < 12 || be32(d.data()) != 0x0020AF30) return false;
  const uint32_t n = be32(&d[4]), table = be32(&d[8]);
  if (n > 4096 || (uint64_t)table + (uint64_t)n * 8 > d.size()) return false;
  for (uint32_t i = 0; i < n; i++) {
    const uint32_t ih = be32(&d[table + i * 8]), ph = be32(&d[table + i * 8 + 4]);
    if ((uint64_t)ih + 0x24 > d.size()) return false;
    TexInfo t;
    t.height = be16(&d[ih]);
    t.width = be16(&d[ih + 2]);
    t.format = be32(&d[ih + 4]);
    t.offset = be32(&d[ih + 8]);
    t.levels = std::max(1, d[ih + 0x22] - d[ih + 0x21] + 1);
    if (ph && (uint64_t)ph + 12 <= d.size()) {
      t.tlut_entries = be16(&d[ph]);
      t.tlut_format = be32(&d[ph + 4]);
      t.tlut_offset = be32(&d[ph + 8]);
    }
    out.push_back(t);
  }
  return true;
}

// Amusement Vision TPL: u32 count, then per texture 16 bytes: u32 GX format, u32 data offset,
// u16 width, u16 height, u16 mip level count, u16 0x1234. Unused slots have offset/size 0.
bool parse_av(const std::vector<uint8_t>& d, std::vector<TexInfo>& out) {
  if (d.size() < 4) return false;
  const uint32_t n = be32(d.data());
  if (n == 0 || n > 4096 || 4 + (uint64_t)n * 16 > d.size()) return false;
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t* e = &d[4 + i * 16];
    if (be16(e + 14) != 0x1234) return false;
    TexInfo t;
    t.format = be32(e);
    t.offset = be32(e + 4);
    t.width = be16(e + 8);
    t.height = be16(e + 10);
    t.levels = std::max<int>(1, be16(e + 12));
    out.push_back(t);
  }
  return true;
}

struct Totals {
  std::atomic<int> files{0}, textures{0}, empty{0}, failed{0}, bad_files{0};
};

std::mutex g_csv_mutex;

void process(const fs::path& root, const fs::path& file, const fs::path& outdir, bool mips, Totals& tot,
             std::vector<std::string>& csv) {
  std::ifstream in(file, std::ios::binary);
  std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::vector<uint8_t> data;
  const std::string name = file.filename().string();
  if (name.size() > 3 && name.substr(name.size() - 3) == ".lz") {
    if (!fzgx::avlz_decompress(raw.data(), raw.size(), data)) {
      tot.bad_files++;
      std::fprintf(stderr, "%s: AV-LZ decompression failed\n", file.string().c_str());
      return;
    }
  } else {
    data = std::move(raw);
  }
  std::vector<TexInfo> texs;
  const bool plain = parse_plain(data, texs);
  if (!plain && !parse_av(data, texs)) {
    tot.bad_files++;
    std::fprintf(stderr, "%s: not a TPL file\n", file.string().c_str());
    return;
  }
  tot.files++;
  std::string base = fs::relative(file, root).generic_string();
  std::replace(base.begin(), base.end(), '/', '_');
  std::vector<uint8_t> rgba;
  std::vector<std::string> rows;
  for (size_t i = 0; i < texs.size(); i++) {
    const TexInfo& t = texs[i];
    if (!t.offset || !t.width || !t.height) {
      tot.empty++;
      continue;
    }
    tex::Tiling til;
    const bool known = tex::tiling(t.format, til);
    const uint32_t bytes = known ? tex::level_bytes(t.format, t.width, t.height) : 0;
    char row[512];
    if (!known || (uint64_t)t.offset + bytes > data.size()) {
      tot.failed++;
      std::snprintf(row, sizeof row, "%s,%zu,0x%X,%d,%d,%d,%s", base.c_str(), i, t.format, t.width, t.height, t.levels,
                    known ? "out of bounds" : "unknown format");
      rows.push_back(row);
      continue;
    }
    const uint8_t* tlut = nullptr;
    if (tex::is_palette_format(t.format) && t.tlut_offset && (uint64_t)t.tlut_offset + t.tlut_entries * 2 <= data.size())
      tlut = &data[t.tlut_offset];
    int w = t.width, h = t.height;
    uint32_t off = t.offset;
    const int levels = mips ? std::min(t.levels, tex::max_levels(w, h)) : 1;
    for (int l = 0; l < levels; l++) {
      const uint32_t lb = tex::level_bytes(t.format, w, h);
      if ((uint64_t)off + lb > data.size()) break;
      rgba.resize((size_t)w * h * 4);
      tex::decode(t.format, &data[off], w, h, rgba.data(), tlut, t.tlut_entries, t.tlut_format);
      char fname[64];
      if (l == 0)
        std::snprintf(fname, sizeof fname, "_%03zu.png", i);
      else
        std::snprintf(fname, sizeof fname, "_%03zu_l%d.png", i, l);
      write_png((outdir / (base + fname)).string(), rgba.data(), w, h);
      off += lb;
      w = std::max(1, w / 2), h = std::max(1, h / 2);
    }
    tot.textures++;
    std::snprintf(row, sizeof row, "%s,%zu,0x%X,%d,%d,%d,ok", base.c_str(), i, t.format, t.width, t.height, t.levels);
    rows.push_back(row);
  }
  std::lock_guard<std::mutex> lock(g_csv_mutex);
  csv.insert(csv.end(), rows.begin(), rows.end());
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: fzgx-tplview <data/files dir> <output dir> [--mips] [--threads N]\n");
    return 2;
  }
  const fs::path root = argv[1], outdir = argv[2];
  bool mips = false;
  unsigned threads = std::max(1u, std::thread::hardware_concurrency());
  for (int i = 3; i < argc; i++) {
    if (!std::strcmp(argv[i], "--mips")) mips = true;
    else if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) threads = (unsigned)std::max(1, std::atoi(argv[++i]));
  }
  std::error_code ec;
  fs::create_directories(outdir, ec);
  std::vector<fs::path> files;
  for (const auto& e : fs::recursive_directory_iterator(root, ec)) {
    if (!e.is_regular_file()) continue;
    const std::string n = e.path().filename().string();
    const bool tpl = n.size() > 4 && n.substr(n.size() - 4) == ".tpl";
    const bool tpllz = n.size() > 7 && n.substr(n.size() - 7) == ".tpl.lz";
    if (tpl || tpllz) files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  Totals tot;
  std::vector<std::string> csv;
  std::atomic<size_t> next{0};
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < threads; t++)
    pool.emplace_back([&] {
      for (size_t i; (i = next++) < files.size();) process(root, files[i], outdir, mips, tot, csv);
    });
  for (auto& t : pool) t.join();
  std::sort(csv.begin(), csv.end());
  std::ofstream idx(outdir / "index.csv");
  idx << "file,index,format,width,height,levels,status\n";
  for (const auto& r : csv) idx << r << "\n";
  std::printf("%zu candidate files: %d TPL files, %d textures decoded, %d empty slots, %d failed, %d unreadable files\n",
              files.size(), tot.files.load(), tot.textures.load(), tot.empty.load(), tot.failed.load(),
              tot.bad_files.load());
  return tot.failed.load() || tot.bad_files.load() ? 1 : 0;
}
