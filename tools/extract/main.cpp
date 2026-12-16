// fzgx-extract: command-line front end of the disc extractor.
//   fzgx-extract <disc image> <output folder>
//   fzgx-extract --verify <disc image>
//   fzgx-extract --hashes <disc image>      print SHA-1 of the program parts (maintainer use)
#include <cstdio>
#include <cstring>
#include <string>

#include "disc.h"
#include "extract.h"
#include "program.h"
#include "sha1.h"

namespace {

int print_hashes(const char* path) {
  fzgx::DiscImage disc;
  std::string error;
  if (!disc.open(path, error)) {
    std::fprintf(stderr, "error: %s\n", error.c_str());
    return 1;
  }
  const auto dol = disc.read_dol();
  std::printf("{\"sys/main.dol\", \"%s\"},\n", fzgx::sha1_hex(dol.data(), dol.size()).c_str());
  if (const fzgx::DiscFile* line = disc.find("enemy_line/line__.bin")) {
    std::vector<uint8_t> rel;
    if (fzgx::unpack_main_program(disc.read_file(*line), rel))
      std::printf("{\"sys/main.rel\", \"%s\"},\n", fzgx::sha1_hex(rel.data(), rel.size()).c_str());
  }
  for (const fzgx::DiscFile& f : disc.files()) {
    if (f.path.size() > 4 && f.path.compare(f.path.size() - 4, 4, ".rel") == 0) {
      const auto data = disc.read_file(f);
      std::printf("{\"files/%s\", \"%s\"},\n", f.path.c_str(), fzgx::sha1_hex(data.data(), data.size()).c_str());
    }
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::strcmp(argv[1], "--hashes") == 0) return print_hashes(argv[2]);

  fzgx::ExtractOptions opt;
  if (argc == 3 && std::strcmp(argv[1], "--verify") == 0) {
    opt.disc_path = argv[2];
    opt.verify_only = true;
  } else if (argc == 3) {
    opt.disc_path = argv[1];
    opt.out_dir = argv[2];
  } else {
    std::fprintf(stderr,
                 "usage: fzgx-extract <disc image> <output folder>\n"
                 "       fzgx-extract --verify <disc image>\n");
    return 2;
  }
  opt.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
  std::string error;
  if (!fzgx::extract_game_data(opt, error)) {
    std::fprintf(stderr, "error: %s\n", error.c_str());
    return 1;
  }
  std::printf("ok\n");
  return 0;
}
