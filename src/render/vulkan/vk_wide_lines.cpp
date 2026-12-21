// macOS: lines drawn as rectangles (docs/RENDERER.md "macOS: MoltenVK"). Metal has only lines of one pixel, the game
// draws wider ones, and Metal has no geometry shader to widen them as OpenGL does (gl/shaders/gx_line.geom). So each
// segment becomes two triangles whose four corners know both ends, and gx.vert -DWIDE_LINES moves them apart.
#include <cstring>

#include "vk_internal.h"

namespace fzgx::render::vk {

namespace {

constexpr int kOtherEndRow = 10, kCorner = 11;  // GpuVertex::mtx entries nothing else uses (gx.vert: in_m2.z, in_m2.w)

}  // namespace

DrawCall WideLines::triangles(const DrawCall& lines) {
  vertices_.clear();
  indices_.clear();
  for (uint32_t i = 0; i + 1 < lines.index_count; i += 2) {
    const GpuVertex* ends[2] = {&lines.vertices[lines.indices[i]], &lines.vertices[lines.indices[i + 1]]};
    const uint32_t first = (uint32_t)vertices_.size();
    for (uint8_t corner = 0; corner < 4; corner++) {  // bit 0: the end, bit 1: the side
      const GpuVertex& other = *ends[(corner & 1) ^ 1];
      GpuVertex v = *ends[corner & 1];
      std::memcpy(v.bin, other.pos, sizeof v.bin);
      v.mtx[kOtherEndRow] = other.mtx[0];
      v.mtx[kCorner] = corner;
      vertices_.push_back(v);
    }
    for (const uint32_t corner : {0u, 1u, 2u, 2u, 1u, 3u}) indices_.push_back(first + corner);
  }
  DrawCall dc = lines;
  dc.vertices = vertices_.data();
  dc.vertex_count = (uint32_t)vertices_.size();
  dc.indices = indices_.data();
  dc.index_count = (uint32_t)indices_.size();
  dc.buf = 0;  // (the static buffer holds the lines)
  return dc;
}

}  // namespace fzgx::render::vk
