// Edge smoothing (MSAA / supersampling, docs/RENDERER.md "Edge smoothing"): which part of the multisampled EFB has been
// resolved into the single-sample EFB that copies, peeks and readbacks read, since its last change. Shared by the
// Vulkan and the OpenGL backend.
//
// Every draw or clear counts the EFB's generation up (the backends' efb_gen_). A reader asks for a rectangle of EFB
// pixels: when the generation is still the one of the last resolve and that rectangle lies inside what was resolved,
// nothing is resolved again (two copies of the same picture, peeks after a copy); otherwise the backend resolves the
// rectangle and add()s it. The area kept is a single rectangle that is always inside what was resolved (the union of
// two rectangles when it is one, else the larger of the two), so it never claims pixels that were not resolved.
#pragma once

#include <algorithm>
#include <cstdint>

namespace fzgx::render {

struct EfbRect {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // EFB pixels, [x0, x1) x [y0, y1)
  bool empty() const { return x1 <= x0 || y1 <= y0; }
  bool inside(const EfbRect& o) const { return x0 >= o.x0 && y0 >= o.y0 && x1 <= o.x1 && y1 <= o.y1; }
  int64_t area() const { return empty() ? 0 : (int64_t)(x1 - x0) * (y1 - y0); }
};

// The rectangle a copy of `x, y, w, h` native pixels reads, in EFB pixels of an EFB of `ew` x `eh` with `sx` x `sy` EFB
// pixels per native pixel: the copy shader reads up to one native pixel beyond the source (the vertical filter's lines
// above and below, the 2x2 box of mipmap copies) and bilinear filtering one EFB pixel more.
inline EfbRect copy_source_rect(int x, int y, int w, int h, int sx, int sy, int ew, int eh) {
  EfbRect r;
  r.x0 = std::clamp(x * sx - sx - 1, 0, ew);
  r.y0 = std::clamp(y * sy - sy - 1, 0, eh);
  r.x1 = std::clamp((x + w) * sx + sx + 1, 0, ew);
  r.y1 = std::clamp((y + h) * sy + sy + 1, 0, eh);
  return r;
}

struct ResolvedArea {
  uint64_t gen = 0;  // the EFB generation the area belongs to (0: nothing resolved)
  EfbRect area;

  bool covers(uint64_t efb_gen, const EfbRect& r) const { return gen == efb_gen && r.inside(area); }
  void add(uint64_t efb_gen, const EfbRect& r) {
    if (gen != efb_gen || area.empty()) {
      gen = efb_gen;
      area = r;
      return;
    }
    // the union, when it is a rectangle (one contains the other, or they share a full side and touch / overlap)
    const bool same_cols = r.x0 == area.x0 && r.x1 == area.x1, same_rows = r.y0 == area.y0 && r.y1 == area.y1;
    if (area.inside(r) || (same_cols && r.y0 <= area.y1 && area.y0 <= r.y1) ||
        (same_rows && r.x0 <= area.x1 && area.x0 <= r.x1)) {
      area = {std::min(r.x0, area.x0), std::min(r.y0, area.y0), std::max(r.x1, area.x1), std::max(r.y1, area.y1)};
    } else if (!r.inside(area) && r.area() > area.area()) {
      area = r;
    }
  }
  void forget() { gen = 0; }
};

}  // namespace fzgx::render
