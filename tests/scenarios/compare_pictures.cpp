// Compares the pictures of two folders (frame dumps of two scenario runs, ProjectZero --dump) with a tolerance:
//   compare_pictures <folder A> <folder B> --max-level L --max-pixels N
// Both folders must hold the same PNG files; each pair must have the same size, and the pictures may differ in at most
// N pixels per picture, by at most L levels in any of R, G, B, A. Prints one line per picture that is not identical
// and a summary; exit code 0 when every picture is within the tolerance, 1 otherwise.
//
// Used by the OpenGL edge smoothing determinism tests (tests/CMakeLists.txt scenario_edge_*_gl_same,
// compare_edge_runs.cmake): OpenGL's multisampled blending is not reproducible to the last level (docs/RENDERER.md
// "Edge smoothing", "OpenGL: a few edge pixels vary"), so two identical runs may differ a little in a few edge pixels of
// blended shapes; everything else must be identical.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// The picture as RGBA bytes (R, G, B, A in memory order), or false.
bool load(const fs::path& path, std::vector<uint8_t>& rgba, int& w, int& h) {
  SDL_Surface* s = SDL_LoadPNG(path.string().c_str());
  if (!s) {
    std::fprintf(stderr, "%s: %s\n", path.string().c_str(), SDL_GetError());
    return false;
  }
  SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(s);
  if (!c) {
    std::fprintf(stderr, "%s: %s\n", path.string().c_str(), SDL_GetError());
    return false;
  }
  w = c->w;
  h = c->h;
  rgba.resize((size_t)w * h * 4);
  for (int y = 0; y < h; y++)
    std::memcpy(&rgba[(size_t)y * w * 4], static_cast<const uint8_t*>(c->pixels) + (size_t)y * c->pitch, (size_t)w * 4);
  SDL_DestroySurface(c);
  return true;
}

std::vector<std::string> pngs(const fs::path& dir) {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (e.is_regular_file() && e.path().extension() == ".png") names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  return names;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: compare_pictures <folder A> <folder B> [--max-level L] [--max-pixels N]\n");
    return 2;
  }
  const fs::path a = argv[1], b = argv[2];
  int max_level = 0;
  long max_pixels = 0;
  for (int i = 3; i + 1 < argc; i += 2) {
    if (std::strcmp(argv[i], "--max-level") == 0) max_level = std::atoi(argv[i + 1]);
    if (std::strcmp(argv[i], "--max-pixels") == 0) max_pixels = std::atol(argv[i + 1]);
  }
  const std::vector<std::string> na = pngs(a), nb = pngs(b);
  if (na.empty()) {
    std::fprintf(stderr, "no pictures in %s\n", a.string().c_str());
    return 1;
  }
  if (na != nb) {
    std::fprintf(stderr, "the folders hold different pictures (%zu in %s, %zu in %s)\n", na.size(), a.string().c_str(),
                 nb.size(), b.string().c_str());
    return 1;
  }
  int identical = 0, within = 0, beyond = 0;
  long most_pixels = 0;
  int most_level = 0;
  for (const std::string& name : na) {
    std::vector<uint8_t> pa, pb;
    int wa = 0, ha = 0, wb = 0, hb = 0;
    if (!load(a / name, pa, wa, ha) || !load(b / name, pb, wb, hb)) return 1;
    if (wa != wb || ha != hb) {
      std::printf("%s: sizes differ (%dx%d, %dx%d)\n", name.c_str(), wa, ha, wb, hb);
      beyond++;
      continue;
    }
    long n = 0;
    int level = 0, fx = -1, fy = -1;
    for (size_t i = 0; i < pa.size(); i += 4) {
      int d = 0;
      for (int k = 0; k < 4; k++) d = std::max(d, std::abs((int)pa[i + k] - (int)pb[i + k]));
      if (d) {
        if (!n) fx = (int)(i / 4 % (size_t)wa), fy = (int)(i / 4 / (size_t)wa);
        n++;
        level = std::max(level, d);
      }
    }
    if (!n) {
      identical++;
      continue;
    }
    most_pixels = std::max(most_pixels, n);
    most_level = std::max(most_level, level);
    const bool ok = n <= max_pixels && level <= max_level;
    (ok ? within : beyond)++;
    std::printf("%s: %ld of %d pixels differ, by up to %d levels (first at %d,%d)%s\n", name.c_str(), n, wa * ha, level,
                fx, fy, ok ? "" : " - beyond the tolerance");
  }
  std::printf("pictures: %d identical, %d within the tolerance (at most %ld pixels by %d levels), %d beyond it; "
              "the most: %ld pixels, %d levels\n",
              identical, within, max_pixels, max_level, beyond, most_pixels, most_level);
  return beyond ? 1 : 0;
}
