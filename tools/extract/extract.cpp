#include "extract.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <vector>

#include "disc.h"
#include "program.h"
#include "sha1.h"
#include "text_windows.h"

namespace fzgx {

namespace fs = std::filesystem;

namespace {

// SHA-1 of the executable parts of the supported disc (F-Zero GX, USA, revision 0). Data files are
// not checked individually; the program parts identify the exact release.
struct KnownHash {
  const char* path;
  const char* sha1;
};
constexpr KnownHash kKnownHashes[] = {
#include "known_hashes.inc"
};

bool write_file(const fs::path& path, const std::vector<uint8_t>& data, std::string& error) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (f) f.write(reinterpret_cast<const char*>(data.data()), (std::streamsize)data.size());
  if (!f) {
    error = "cannot write " + path.string();
    return false;
  }
  return true;
}

}  // namespace

bool extract_game_data(const ExtractOptions& opt, std::string& error) {
  auto log = [&](const std::string& s) {
    if (opt.log) opt.log(s);
  };

  DiscImage disc;
  if (!disc.open(opt.disc_path, error)) return false;
  if (disc.game_id() != "GFZE01" || disc.disc_number() != 0 || disc.revision() != 0) {
    error = "this is \"" + disc.title() + "\" (" + disc.game_id() + ", revision " + std::to_string(disc.revision()) +
            "); only F-Zero GX USA (GFZE01, revision 0) is supported";
    return false;
  }
  log("disc: " + disc.title() + " (" + disc.game_id() + ")");

  // Collect everything that will be written, keyed by output path.
  std::map<std::string, std::vector<uint8_t>> sys;
  sys["sys/boot.bin"] = disc.boot_header();
  sys["sys/bi2.bin"] = disc.bi2();
  sys["sys/apploader.img"] = disc.read_apploader();
  sys["sys/main.dol"] = disc.read_dol();
  sys["sys/fst.bin"] = disc.fst();

  const DiscFile* line = disc.find("enemy_line/line__.bin");
  if (!line) {
    error = "the disc has no enemy_line/line__.bin (main program)";
    return false;
  }
  if (!unpack_main_program(disc.read_file(*line), sys["sys/main.rel"])) {
    error = "the main program (enemy_line/line__.bin) could not be decoded";
    return false;
  }

  // Verify the program parts against the known release.
  for (const KnownHash& k : kKnownHashes) {
    const std::string path = k.path;
    std::string got;
    if (auto it = sys.find(path); it != sys.end()) {
      got = sha1_hex(it->second.data(), it->second.size());
    } else if (const DiscFile* f = disc.find(path.substr(6))) {  // "files/..."
      const std::vector<uint8_t> data = disc.read_file(*f);
      got = sha1_hex(data.data(), data.size());
    }
    if (got != k.sha1) {
      error = path + " does not match the supported release (modified or different disc image)";
      return false;
    }
  }
  log("disc verified");
  if (opt.verify_only) return true;

  const fs::path out(opt.out_dir);
  std::string manifest;
  auto add = [&](const std::string& rel_path, const std::vector<uint8_t>& data) {
    if (!write_file(out / rel_path, data, error)) return false;
    manifest += sha1_hex(data.data(), data.size()) + " " + std::to_string(data.size()) + " " + rel_path + "\n";
    return true;
  };

  for (const auto& [path, data] : sys)
    if (!add(path, data)) return false;

  size_t done = 0;
  for (const DiscFile& f : disc.files()) {
    if (!add("files/" + f.path, disc.read_file(f))) return false;
    if (opt.progress) opt.progress(done + 1, disc.files().size());
    if (++done % 500 == 0) log("extracted " + std::to_string(done) + " / " + std::to_string(disc.files().size()) + " files");
  }
  log("extracted " + std::to_string(done) + " files");

  if (!write_file(out / "manifest.txt", std::vector<uint8_t>(manifest.begin(), manifest.end()), error)) return false;
  const std::string marker = "game GFZE01\nrevision 0\nlayout " + std::to_string(kDataLayoutVersion) + "\n";
  return write_file(out / "fzgx-data.txt", std::vector<uint8_t>(marker.begin(), marker.end()), error);
}

bool identify_disc(const std::string& disc_path, DiscInfo& info, std::string& error) {
  DiscImage disc;
  if (!disc.open(disc_path, error)) return false;
  info.game_id = disc.game_id();
  info.title = disc.title();
  info.disc_number = disc.disc_number();
  info.revision = disc.revision();
  info.supported = info.game_id == "GFZE01" && info.disc_number == 0 && info.revision == 0;
  return true;
}

bool data_folder_is_valid(const std::string& dir) {
  std::ifstream f(fs::path(dir) / "fzgx-data.txt");
  std::string line, all;
  while (std::getline(f, line)) all += line + "\n";
  return all == "game GFZE01\nrevision 0\nlayout " + std::to_string(kDataLayoutVersion) + "\n" &&
         fs::exists(fs::path(dir) / "sys" / "main.rel") && text_windows_valid(dir);
}

}  // namespace fzgx
