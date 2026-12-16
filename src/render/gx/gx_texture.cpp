// GX texture objects, palettes and the texture cache.
//
// Textures are decoded from game memory (big-endian GX texel formats, see texdecode.h) to RGBA8
// when a draw first uses them, and cached by image pointer + format + size + mip levels + palette.
// The cache re-hashes the image bytes at most once per frame (display copy), so textures the game
// rewrites in place are picked up. GXCopyTex destinations are identity handles: the copy stays on
// the GPU and a texture object pointing at the destination samples it while the memory there is
// unchanged since the copy. A copy the game's CPU reads is read back into its memory on request
// (gx.h GXPortCopyToMemory, copy_to_memory at the end of the namespace) and forgotten afterwards.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unordered_map>

#include "gx_internal.h"
#include "interp.h"
#include "texdecode.h"
#include "texencode.h"

namespace fzgx::render::gx {

namespace {

struct CacheEntry {
  TexId id = 0;
  uint64_t mem_hash = 0;
  uint32_t bytes = 0;
  uint64_t checked_frame = 0;
  uint64_t last_used = 0;
};

struct CopyEntry {
  TexId id = 0;
  int w = 0, h = 0;
  uint32_t fmt = 0, bytes = 0;
  uint64_t mem_hash = 0;
  uint64_t checked_frame = 0;
  uint64_t last_used = 0;
  bool mips = false;  // renderer-made detail levels (a mipmap copy of the shadow pass): sampled with them
  Rect src;           // the copy's source rectangle, native EFB pixels (copy_to_memory)
  float aspect = 0;   // the display aspect of the picture it was copied from (copy_to_memory: the middle part)
};

std::unordered_map<uint64_t, CacheEntry> g_cache;
std::unordered_map<const void*, CopyEntry> g_copies;
std::vector<uint8_t> g_rgba;

constexpr uint64_t kEvictFrames = 600;  // unused for 10 seconds: free the GPU texture

// tex::hash_bytes for texture_new_frame's check of the EFB copies, whose memory the game may have freed and used again
// since the copy (that is what the check looks for). In the checking build (docs/OUT_OF_BOUNDS.md) that read is the
// port's own and not the game's, so it is not checked (the other hashes, of memory the game hands to the GX calls, are).
// The same hash: a copy of hash_bytes' loop, since a checked function cannot be inlined into an unchecked one.
#if defined(__clang__) || defined(__GNUC__)
__attribute__((no_sanitize("address")))
#endif
uint64_t hash_copy_memory(const void* data, size_t size) {
  constexpr uint64_t K1 = 0x9E3779B185EBCA87ull, K2 = 0xC2B2AE3D27D4EB4Full, K3 = 0x165667B19E3779F9ull;
  auto rotl = [](uint64_t v, int r) { return (v << r) | (v >> (64 - r)); };
  const uint8_t* p = (const uint8_t*)data;
  const uint64_t seed = 0;
  uint64_t a = seed + K1 + K2, b = seed + K2, c = seed, d = seed - K1;
  size_t i = 0;
  for (; i + 32 <= size; i += 32) {
    uint64_t w[4];
    __builtin_memcpy(w, p + i, 32);
    a = rotl(a + w[0] * K2, 31) * K1;
    b = rotl(b + w[1] * K2, 31) * K1;
    c = rotl(c + w[2] * K2, 31) * K1;
    d = rotl(d + w[3] * K2, 31) * K1;
  }
  uint64_t h = rotl(a, 1) + rotl(b, 7) + rotl(c, 12) + rotl(d, 18) + (uint64_t)size * K3;
  for (; i + 8 <= size; i += 8) {
    uint64_t w;
    __builtin_memcpy(&w, p + i, 8);
    h = rotl(h ^ (rotl(w * K2, 31) * K1), 27) * K1 + K3;
  }
  for (; i < size; i++) h = rotl(h ^ (p[i] * K3), 11) * K1;
  h ^= h >> 33;
  h *= K2;
  h ^= h >> 29;
  h *= K3;
  h ^= h >> 32;
  return h;
}

inline uint64_t mix(uint64_t h, uint64_t v) {
  h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
  return h * 0xBF58476D1CE4E5B9ull;
}

int tex_levels(const TexObj& t) {
  if (!t.mipmap || t.min_filter == GX_NEAR || t.min_filter == GX_LINEAR) return 1;
  const int lmax = (int)std::floor(std::max(0.0f, t.max_lod)) + 1;
  return std::clamp(lmax, 1, tex::max_levels(t.width, t.height));
}

SamplerDesc sampler_of(const TexObj& t, int levels) {
  SamplerDesc s;
  s.wrap_s = t.wrap_s;
  s.wrap_t = t.wrap_t;
  s.min_filter = levels > 1 ? t.min_filter : (uint8_t)(t.min_filter & 1);
  s.mag_filter = t.mag_filter;
  s.max_aniso = t.max_aniso;
  s.min_lod = std::clamp(t.min_lod, 0.0f, (float)(levels - 1));
  // A limit at or above the texture's last level limits nothing (the level is clamped to the last one anyway): no
  // limit then, so that textures with different numbers of levels share their sampler. The sampler cache would
  // otherwise keep growing in a long session with every new combination of level count, wrap modes and LOD bias.
  s.max_lod = t.max_lod >= (float)(levels - 1) ? kLodNoClamp : std::clamp(t.max_lod, s.min_lod, (float)(levels - 1));
  s.lod_bias = t.lod_bias;
  return s;
}

// ---- texture options (0.4.0; render.h set_texture_options, docs/RENDERER.md "Texture options") ------------------
// The player's options as the draws use them: taken again whenever their generation changes (one atomic read a draw),
// and then the backend forgets its samplers (Backend::drop_samplers), so that its cache only holds the descs of the
// options in use. With the default options every desc is the game's own (sampler_of), exactly as before 0.4.0.
TextureOptions g_tex_opts;
uint32_t g_tex_opts_gen = 0;
bool g_tex_opts_default = true;

void take_texture_options() {
  const uint32_t gen = texture_options_generation();
  if (gen == g_tex_opts_gen) return;
  g_tex_opts_gen = gen;
  g_tex_opts = texture_options();
  g_tex_opts_default = g_tex_opts == TextureOptions{};
  if (Backend* be = backend()) be->drop_samplers();
}

// Both filters take the nearest texel (the game's own choice for lookup ramps, LED signs and pixel screens).
bool point_filters(const SamplerDesc& s) { return s.mag_filter == GX_NEAR && (s.min_filter & 1) == 0; }

// The options on the desc of a decoded game texture with `levels` detail levels. Filter and anisotropic filtering:
// only in 3D (perspective) draws, so that text, the HUD, menus and movies stay as they are; a texture the game
// point-samples in either direction keeps its filters under Bilinear. Sharpness: every texture with detail levels.
void apply_texture_options(SamplerDesc& s, int levels, bool perspective) {
  const TextureOptions& o = g_tex_opts;
  if (perspective) {
    if (o.filter == TexFilter::Nearest) {
      // pixelated up close; the detail levels still blended (as the game's own point-sampled textures)
      s.mag_filter = GX_NEAR;
      s.min_filter = levels > 1 ? GX_NEAR_MIP_LIN : GX_NEAR;
    } else if (o.filter == TexFilter::Bilinear && s.mag_filter != GX_NEAR && (s.min_filter & 1) != 0) {
      s.mag_filter = GX_LINEAR;
      s.min_filter = levels > 1 ? GX_LIN_MIP_NEAR : GX_LINEAR;  // the nearest detail level, not a blend of two
    }
    if (o.aniso > 0) {  // forced exactly (1 = off), also without detail levels
      int log2 = 0;
      while ((2 << log2) <= o.aniso && log2 < 4) log2++;
      s.max_aniso = (uint8_t)log2;
      s.aniso_any_level = true;
    }
    // never anisotropic on point-sampled textures: neither forced nor the game's own (its 4x on most course textures
    // under Nearest with "as the game asks"; the drivers would filter a nearest sampler anisotropically each their own
    // way). Only with options set: the default descs stay the game's.
    if (point_filters(s)) {
      s.max_aniso = 0;
      s.aniso_any_level = false;
    }
  }
  // sharper = a smaller detail-level bias, a quarter level a step (the backends limit it to what the GPU offers)
  if (o.sharpness_q != 0 && levels > 1) s.lod_bias = std::clamp(s.lod_bias - 0.25f * (float)o.sharpness_q, -4.0f, 4.0f);
}

// The sampler of an EFB copy's texture: the game's filters; a mipmap copy of the shadow pass (renderer-made detail
// levels) blends them as trilinear (or the nearest level when the game samples the texture point by point).
SamplerDesc copy_sampler(const TexObj& t, bool mips) {
  SamplerDesc s = sampler_of(t, 1);
  if (mips) {
    s.min_filter = (t.min_filter & 1) ? GX_LIN_MIP_LIN : GX_NEAR_MIP_NEAR;
    s.min_lod = 0.0f;
    s.max_lod = kLodNoClamp;
  }
  return s;
}

// A texture the game no longer uses: kept while recorded pictures of the frame interpolation may still draw it.
void destroy_tex(Backend* be, TexId id) {
  if (!interp::defer_destroy(id)) be->destroy_texture(id);
}

TexId upload(const TexObj& t, int levels, const TlutSlot* tl) {
  Backend* be = backend();
  const TexId id = be->create_texture(t.width, t.height, levels);
  if (!id) return 0;
  const uint8_t* src = static_cast<const uint8_t*>(t.image);
  int w = t.width, h = t.height;
  for (int l = 0; l < levels; l++) {
    g_rgba.resize((size_t)w * h * 4);
    if (tl)
      tex::decode(t.format, src, w, h, g_rgba.data(), tl->data.data(), tl->entries, tl->format);
    else
      tex::decode(t.format, src, w, h, g_rgba.data());
    be->upload_texture(id, l, w, h, g_rgba.data());
    src += tex::level_bytes(t.format, w, h);
    w = std::max(1, w / 2), h = std::max(1, h / 2);
  }
  stats_mut().texture_uploads++;
  return id;
}

}  // namespace

void update_texsize(int map) {
  const TexObj& t = g.texmap[map];
  const float w = std::max<float>(1.0f, t.width), h = std::max<float>(1.0f, t.height);
  g.pu.texsize[map][0] = w, g.pu.texsize[map][1] = h;
  g.pu.texsize[map][2] = 1.0f / w, g.pu.texsize[map][3] = 1.0f / h;
}

void resolve_textures(DrawCall& dc, uint32_t used_maps) {
  // the shadow pass asked for starts with its first draw (gx_state.cpp; its rectangle: this draw's scissor box)
  if (g_pass.pending) pass_start(dc.scissor);
  StageScope scope(Stage::Textures);
  Backend* be = backend();
  const uint64_t frame = frame_number();
  take_texture_options();  // (one atomic read; the options changed: the backend's samplers are dropped)
  const bool options = !g_tex_opts_default;
  const bool perspective = g.proj_type == GX_PERSPECTIVE;
  for (int m = 0; m < 8; m++) {
    dc.tex[m] = 0;
    if (!(used_maps & (1u << m)) || !g.texmap_loaded[m]) continue;
    const TexObj& t = g.texmap[m];
    if (!t.image || !t.width || !t.height) continue;

    // EFB copy at this address?
    if (!g_copies.empty()) {
      auto it = g_copies.find(t.image);
      if (it != g_copies.end()) {
        CopyEntry& c = it->second;
        bool valid = true;
        if (c.checked_frame != frame) {
          c.checked_frame = frame;
          valid = tex::hash_bytes(t.image, c.bytes) == c.mem_hash;
        }
        if (valid) {
          c.last_used = frame;
          dc.tex[m] = c.id;
          dc.samp[m] = copy_sampler(t, c.mips);  // (the texture options never apply to EFB copies)
          stats_mut().texture_cache_hits++;
          continue;
        }
        destroy_tex(be, c.id);  // the game overwrote the memory: it is an ordinary texture now
        g_copies.erase(it);
      }
    }

    const int levels = tex_levels(t);
    const TlutSlot* tl = nullptr;
    uint64_t key = mix(mix(mix(0, (uint64_t)(uintptr_t)t.image), t.format), ((uint64_t)t.width << 32) | ((uint64_t)t.height << 8) | (uint64_t)levels);
    if (tex::is_palette_format(t.format)) {
      tl = &g.tlut[std::min<uint32_t>(t.tlut_name, 19)];
      key = mix(key, tl->hash ^ ((uint64_t)tl->format << 56) ^ tl->entries);
    }
    const uint32_t bytes = tex::image_bytes(t.format, t.width, t.height, levels);
    if (!bytes) continue;
    CacheEntry& e = g_cache[key];
    if (e.id && e.checked_frame != frame) {
      e.checked_frame = frame;
      const uint64_t hsh = tex::hash_bytes(t.image, bytes);
      if (hsh != e.mem_hash) {
        destroy_tex(be, e.id);
        e.id = 0;
      }
    } else if (e.id) {
      stats_mut().texture_cache_hits++;
    }
    if (!e.id) {
      e.id = upload(t, levels, tl);
      e.mem_hash = tex::hash_bytes(t.image, bytes);
      e.bytes = bytes;
      e.checked_frame = frame;
    }
    e.last_used = frame;
    dc.tex[m] = e.id;
    dc.samp[m] = sampler_of(t, levels);
    if (options) apply_texture_options(dc.samp[m], levels, perspective);
  }
}

void register_efb_copy(const void* dest, TexId id, int w, int h, uint32_t fmt, uint32_t bytes, const Rect& src,
                       float aspect, bool mips) {
  if (!dest) {
    destroy_tex(backend(), id);
    return;
  }
  CopyEntry& c = g_copies[dest];
  if (c.id && c.id != id) destroy_tex(backend(), c.id);  // (the same id: the backend overwrote it)
  c.id = id;
  c.w = w, c.h = h;
  c.fmt = fmt;
  c.bytes = std::max<uint32_t>(bytes, 32);
  c.mem_hash = tex::hash_bytes(dest, c.bytes);
  c.checked_frame = frame_number();
  c.last_used = frame_number();
  c.mips = mips;
  c.src = src;
  c.aspect = aspect;
}

TexId efb_copy_at(const void* dest) {
  if (!dest) return 0;
  auto it = g_copies.find(dest);
  return it != g_copies.end() ? it->second.id : 0;
}

void texture_new_frame() {
  const uint64_t frame = frame_number();
  if (frame % 60) return;
  Backend* be = backend();
  for (auto it = g_cache.begin(); it != g_cache.end();) {
    if (it->second.last_used + kEvictFrames < frame || !it->second.id) {
      if (be && it->second.id) destroy_tex(be, it->second.id);
      it = g_cache.erase(it);
    } else {
      ++it;
    }
  }
  // An EFB copy is what the console has in memory at its destination: it is dropped only once the game has written
  // that memory (or copied there again), never just for not being used - a texture the game renders once and shows
  // much later (the machines' shadows are rendered when a race loads, before the course intro) would otherwise be
  // decoded from the destination memory, which natively never receives the texels (garbage under the machines).
  for (auto it = g_copies.begin(); it != g_copies.end();) {
    CopyEntry& c = it->second;
    if (c.last_used + kEvictFrames < frame && c.checked_frame != frame) {
      c.checked_frame = frame;
      if (hash_copy_memory(it->first, c.bytes) != c.mem_hash) {
        if (be) destroy_tex(be, c.id);
        it = g_copies.erase(it);
        continue;
      }
    }
    ++it;
  }
}

void destroy_all_textures() {
  interp::drop_recordings();  // they draw with these textures
  Backend* be = backend();
  if (be) {
    for (auto& [k, e] : g_cache)
      if (e.id) be->destroy_texture(e.id);
    for (auto& [k, c] : g_copies)
      if (c.id) be->destroy_texture(c.id);
  }
  g_cache.clear();
  g_copies.clear();
}

void texture_resources(Resources& r) {
  r.texture_cache = g_cache.size();
  r.efb_copies = g_copies.size();
}

// ---- EFB copies read back into memory (0.6.0; gx.h GXPortCopyToMemory, docs/RENDERER.md "Copies read by the CPU") --
// The race captures of the Master-class staff roll: the game sends the copy's memory to ARAM, so the bytes must be
// there. The copy's texture (internal resolution, RGBA8 in the decoded layout of its format: copy.frag) is read back,
// reduced to the copy's native size by averaging, encoded in its format (texencode.h) and written at its destination.

namespace {

// The middle of the native 640-pixel-wide frame, and the widest picture of the console (the game's 16:9 mode). A
// picture shown wider than 16:9 (the ultrawide option's race pictures, docs/WIDESCREEN.md) is the same frame widened
// by k = aspect / (16/9) with the same vertical field of view: the console's 16:9 view is its native columns
// 320 + (x - 320) / k.
constexpr double kFrameMiddle = 320.0;
constexpr double kConsoleWidest = 16.0 / 9.0;

// The source pixels one output pixel covers along an axis: from `first` on, each with its share of the output pixel's
// interval (a partly covered pixel at either end less than 1); `total` = the interval's length (the shares' sum);
// `whole`: every share is 1 (an output pixel of whole source pixels, as without the ultrawide crop).
struct Span {
  int first = 0;
  std::vector<float> w;
  float total = 0;
  bool whole = true;
};

// The output pixels' spans when the source interval [from, to) (source pixels, may be fractional) is cut into
// `out_size` equal parts; the interval is limited to the source's [0, src_size).
std::vector<Span> spans_of(double from, double to, int src_size, int out_size) {
  std::vector<Span> v((size_t)out_size);
  const double step = (to - from) / out_size;
  for (int i = 0; i < out_size; i++) {
    const double a = std::clamp(from + step * i, 0.0, (double)src_size);
    const double b = std::clamp(from + step * (i + 1), a, (double)src_size);
    Span& s = v[(size_t)i];
    s.first = std::min((int)std::floor(a), src_size - 1);
    const int last = std::max(s.first, std::min((int)std::ceil(b) - 1, src_size - 1));
    for (int p = s.first; p <= last; p++) s.w.push_back((float)(std::min(b, p + 1.0) - std::max(a, (double)p)));
    s.total = (float)(b - a);
    if (!(s.total > 0)) {  // (an empty interval: the nearest pixel)
      s.w.assign(1, 1.0f);
      s.total = 1.0f;
    }
    for (float x : s.w) s.whole = s.whole && x == 1.0f;
  }
  return v;
}

// The area average of the columns [x0, x1) (fractional) of a w x h RGBA8 picture, all of its rows, onto ow x oh
// pixels: each output pixel is the mean of the source area it covers, partly covered pixels weighted by their share.
// Rows first (an output row's source rows summed into one row, only the columns the output uses; whole rows - always,
// the copy textures have whole internal pixels per native one - as integers), then the columns of that row.
void area_average(const std::vector<uint8_t>& src, int w, int h, double x0, double x1, int ow, int oh,
                  std::vector<uint8_t>& out) {
  const std::vector<Span> cols = spans_of(x0, x1, w, ow), rows = spans_of(0.0, h, h, oh);
  const int c0 = cols.front().first, c1 = cols.back().first + (int)cols.back().w.size();  // the columns used
  const size_t n = (size_t)(c1 - c0) * 4;
  out.assign((size_t)ow * oh * 4, 0);
  std::vector<float> acc(n);
  std::vector<uint32_t> isum(n);
  for (int j = 0; j < oh; j++) {
    const Span& r = rows[(size_t)j];
    if (r.whole) {
      std::fill(isum.begin(), isum.end(), 0u);
      for (size_t k = 0; k < r.w.size(); k++) {
        const uint8_t* row = &src[((size_t)(r.first + (int)k) * w + c0) * 4];
        for (size_t x = 0; x < n; x++) isum[x] += row[x];
      }
      for (size_t x = 0; x < n; x++) acc[x] = (float)isum[x];
    } else {
      std::fill(acc.begin(), acc.end(), 0.0f);
      for (size_t k = 0; k < r.w.size(); k++) {
        const uint8_t* row = &src[((size_t)(r.first + (int)k) * w + c0) * 4];
        const float wt = r.w[k];
        for (size_t x = 0; x < n; x++) acc[x] += wt * (float)row[x];
      }
    }
    uint8_t* o = &out[(size_t)j * ow * 4];
    for (int i = 0; i < ow; i++, o += 4) {
      const Span& c = cols[(size_t)i];
      float sum[4] = {};
      for (size_t k = 0; k < c.w.size(); k++) {
        const float* a = &acc[(size_t)(c.first - c0 + (int)k) * 4];
        for (int ch = 0; ch < 4; ch++) sum[ch] += c.w[k] * a[ch];
      }
      const float scale = 1.0f / (c.total * r.total);
      for (int ch = 0; ch < 4; ch++) o[ch] = (uint8_t)std::clamp(std::floor(sum[ch] * scale + 0.5f), 0.0f, 255.0f);
    }
  }
}

// The name of a copy format in the read-back's log line (gx.h GXTexFmt / GX_CTF_*).
const char* copy_format_name(uint32_t fmt) {
  switch (fmt) {
    case 0x00: return "I4";
    case 0x01: return "I8";
    case 0x02: return "IA4";
    case 0x03: return "IA8";
    case 0x04: return "RGB565";
    case 0x05: return "RGB5A3";
    case 0x06: return "RGBA8";
    case 0x11: return "Z8";
    case 0x13: return "Z16";
    case 0x16: return "Z24X8";
    case 0x20: return "R4";
    case 0x22: return "RA4";
    case 0x23: return "RA8";
    case 0x26: return "YUVA8";
    case 0x27: return "A8";
    case 0x28: return "R8";
    case 0x29: return "G8";
    case 0x2A: return "B8";
    case 0x2B: return "RG8";
    case 0x2C: return "GB8";
    case 0x30: return "Z4";
    case 0x39: return "Z8M";
    case 0x3A: return "Z8L";
    case 0x3C: return "Z16L";
    default: return "?";
  }
}

// FZGX_CAPTURE_DUMP=<folder> (development; docs/RENDERER.md "Copies read by the CPU"): every read-back is also written
// there as a PNG of what the memory now holds (decoded at the copy's native size, opaque: an I8 capture decodes with
// its intensity as alpha, which a picture viewer would blend): copy_readback_<n>.png, n counting from 1 in the session.
// The folder is made when it is not there yet. copy_to_memory only keeps the bytes it wrote (g_pending_dump);
// write_copy_readback_dump writes the PNG after the --perf "readback" stage (GXPortCopyToMemory), so the stage's time
// is the read-back's alone in a dump run too.
bool capture_dump_wanted() {
  static const bool on = [] {
    const char* e = std::getenv("FZGX_CAPTURE_DUMP");
    return e && *e;
  }();
  return on;
}

const char* capture_dump_dir() {
  static const char* dir = [] {
    const char* e = std::getenv("FZGX_CAPTURE_DUMP");
    if (!e || !*e) return (const char*)nullptr;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(e), ec);
    return e;
  }();
  return dir;
}

uint32_t g_readbacks = 0;  // read-backs done in the session (the dump files' numbers)

// The last read-back's bytes for write_copy_readback_dump (number 0: none waiting)
struct PendingDump {
  std::vector<uint8_t> bytes;  // as written into memory (the copy's format and tiles)
  int w = 0, h = 0;
  uint32_t fmt = 0;
  uint32_t number = 0;
};
PendingDump g_pending_dump;

}  // namespace

bool copy_to_memory(void* dest, uint32_t size) {
  Backend* be = backend();
  if (!dest || !be) return false;
  auto it = g_copies.find(dest);
  if (it == g_copies.end()) return false;
  CopyEntry& c = it->second;
  if (tex::hash_bytes(dest, c.bytes) != c.mem_hash) {
    // the game wrote this memory after the copy: the port cannot tell which bytes it wrote, so the memory stays as it
    // is and the copy is dropped, an ordinary texture's memory again (as resolve_textures does). On the console the
    // copy's texels are in memory from the copy on, so the bytes the game did not write would hold the copy; the
    // game never writes a capture buffer between its copy and the store (game.c), so this does not happen there.
    destroy_tex(be, c.id);
    g_copies.erase(it);
    return false;
  }
  if (!tex::can_encode(c.fmt) || c.w <= 0 || c.h <= 0) return false;
  const auto start = std::chrono::steady_clock::now();
  // the columns of the copy's texture that hold the console's view: all of them, or of a picture shown wider than
  // 16:9 the middle part (the texture spans the source rectangle's native columns src.x .. src.x + src.w); only the
  // columns they touch are read back (at 32:9 half of the texture)
  const double k = c.aspect > kConsoleWidest + 1e-4 ? (double)c.aspect / kConsoleWidest : 1.0;
  int tw = 0, th = 0;
  std::vector<uint8_t> rgba;
  bool read = be->texture_size(c.id, tw, th) && tw > 0 && th > 0;
  double x0 = 0.0, x1 = tw;
  if (read && k > 1.0 && c.src.w > 0) {
    const double per = (double)tw / c.src.w;  // texture pixels per native column
    x0 = std::clamp((kFrameMiddle + (c.src.x - kFrameMiddle) / k - c.src.x) * per, 0.0, (double)tw);
    x1 = std::clamp((kFrameMiddle + (c.src.x + c.src.w - kFrameMiddle) / k - c.src.x) * per, x0, (double)tw);
  }
  const int first = std::min((int)std::floor(x0), tw - 1);
  const Rect part{first, 0, std::max(1, std::min((int)std::ceil(x1), tw) - first), th};
  read = read && be->read_texture_rgba(c.id, part, rgba) && rgba.size() >= (size_t)part.w * part.h * 4;
  if (!read) {
    std::fprintf(stderr, "render: warning: an EFB copy (%dx%d %s) could not be read back from the GPU; its memory "
                         "keeps its old bytes\n", c.w, c.h, copy_format_name(c.fmt));
    return false;
  }
  std::vector<uint8_t> small;
  area_average(rgba, part.w, th, x0 - first, x1 - first, c.w, c.h, small);
  const uint32_t bytes = tex::level_bytes(c.fmt, c.w, c.h);
  std::vector<uint8_t> enc(bytes);
  tex::encode(c.fmt, small.data(), c.w, c.h, enc.data());
  std::memcpy(dest, enc.data(), std::min(size, bytes));
  // forgotten: the memory is the copy from now on (a later texture at this address - e.g. another buffer the game
  // allocates there - is decoded from it, never given this GPU copy by mistake)
  destroy_tex(be, c.id);
  const int w = c.w, h = c.h;
  const uint32_t fmt = c.fmt;
  g_copies.erase(it);
  stats_mut().copy_readbacks++;
  g_readbacks++;
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  if (k > 1.0)
    std::printf("render: EFB copy read back to memory: %dx%d %s from %dx%d, the middle 1/%.2f (the 16:9 view of a "
                "picture shown at %.2f:1), picture %llu, %.1f ms\n", w, h, copy_format_name(fmt), tw, th, k,
                k * kConsoleWidest, (unsigned long long)frame_number(), ms);
  else
    std::printf("render: EFB copy read back to memory: %dx%d %s from %dx%d, the whole picture, picture %llu, %.1f ms\n",
                w, h, copy_format_name(fmt), tw, th, (unsigned long long)frame_number(), ms);
  if (capture_dump_wanted()) {
    g_pending_dump.bytes = std::move(enc);
    g_pending_dump.w = w;
    g_pending_dump.h = h;
    g_pending_dump.fmt = fmt;
    g_pending_dump.number = g_readbacks;
  }
  return true;
}

void write_copy_readback_dump() {
  if (!g_pending_dump.number) return;
  const PendingDump d = std::move(g_pending_dump);
  g_pending_dump = PendingDump{};
  const char* dir = capture_dump_dir();
  if (!dir) return;
  std::vector<uint8_t> shown((size_t)d.w * d.h * 4);
  tex::decode(d.fmt, d.bytes.data(), d.w, d.h, shown.data());
  for (size_t i = 3; i < shown.size(); i += 4) shown[i] = 255;
  char name[64];
  std::snprintf(name, sizeof name, "/copy_readback_%03u.png", d.number);
  if (!write_png(std::string(dir) + name, shown.data(), d.w, d.h))
    std::fprintf(stderr, "render: warning: FZGX_CAPTURE_DUMP: could not write %s%s\n", dir, name);
}

}  // namespace fzgx::render::gx

using namespace fzgx::render;
using namespace fzgx::render::gx;

namespace {

inline TexObj* tobj(GXTexObj* o) { return reinterpret_cast<TexObj*>(o); }
inline const TexObj* tobj(const GXTexObj* o) { return reinterpret_cast<const TexObj*>(o); }

void init_obj(GXTexObj* obj, const void* image, u16 width, u16 height, uint32_t fmt, GXTexWrapMode ws, GXTexWrapMode wt,
              GXBool mipmap) {
  std::memset(obj, 0, sizeof *obj);
  TexObj* t = tobj(obj);
  t->magic = kTexObjMagic;
  t->image = image;
  t->width = width;
  t->height = height;
  t->format = fmt;
  t->wrap_s = (uint8_t)ws;
  t->wrap_t = (uint8_t)wt;
  t->mipmap = mipmap ? 1 : 0;
  t->mag_filter = GX_LINEAR;
  t->max_aniso = GX_ANISO_1;
  t->edge_lod = 0;
  t->bias_clamp = 0;
  if (mipmap) {
    t->min_filter = GX_LIN_MIP_LIN;
    t->min_lod = 0.0f;
    t->max_lod = (float)(tex::max_levels(width, height) - 1);
  } else {
    t->min_filter = GX_LINEAR;
    t->min_lod = t->max_lod = 0.0f;
  }
}

}  // namespace

extern "C" {

void GXInitTexObj(GXTexObj* obj, const void* image_ptr, u16 width, u16 height, GXTexFmt format, GXTexWrapMode wrap_s,
                  GXTexWrapMode wrap_t, GXBool mipmap) {
  init_obj(obj, image_ptr, width, height, (uint32_t)format, wrap_s, wrap_t, mipmap);
}

void GXInitTexObjCI(GXTexObj* obj, const void* image_ptr, u16 width, u16 height, GXCITexFmt format,
                    GXTexWrapMode wrap_s, GXTexWrapMode wrap_t, GXBool mipmap, u32 tlut_name) {
  init_obj(obj, image_ptr, width, height, (uint32_t)format, wrap_s, wrap_t, mipmap);
  tobj(obj)->is_ci = 1;
  tobj(obj)->tlut_name = tlut_name;
}

void GXInitTexObjLOD(GXTexObj* obj, GXTexFilter min_filt, GXTexFilter mag_filt, f32 min_lod, f32 max_lod, f32 lod_bias,
                     GXBool bias_clamp, GXBool do_edge_lod, GXAnisotropy max_aniso) {
  TexObj* t = tobj(obj);
  t->min_filter = (uint8_t)min_filt;
  t->mag_filter = (uint8_t)mag_filt;
  t->min_lod = std::clamp(min_lod, 0.0f, 10.0f);
  t->max_lod = std::clamp(max_lod, 0.0f, 10.0f);
  t->lod_bias = std::clamp(lod_bias, -4.0f, 3.99f);
  t->bias_clamp = bias_clamp ? 1 : 0;
  t->edge_lod = do_edge_lod ? 1 : 0;
  t->max_aniso = (uint8_t)max_aniso;
}

void GXInitTexObjData(GXTexObj* obj, const void* image_ptr) { tobj(obj)->image = image_ptr; }

void GXInitTexObjWrapMode(GXTexObj* obj, GXTexWrapMode s, GXTexWrapMode t) {
  tobj(obj)->wrap_s = (uint8_t)s;
  tobj(obj)->wrap_t = (uint8_t)t;
}

void GXInitTexObjTlut(GXTexObj* obj, u32 tlut_name) { tobj(obj)->tlut_name = tlut_name; }

void* GXGetTexObjData(const GXTexObj* obj) { return const_cast<void*>(tobj(obj)->image); }
u16 GXGetTexObjWidth(const GXTexObj* obj) { return tobj(obj)->width; }
u16 GXGetTexObjHeight(const GXTexObj* obj) { return tobj(obj)->height; }
GXTexFmt GXGetTexObjFmt(const GXTexObj* obj) { return (GXTexFmt)tobj(obj)->format; }

void GXGetTexObjAll(const GXTexObj* obj, void** image_ptr, u16* width, u16* height, GXTexFmt* format,
                    GXTexWrapMode* wrap_s, GXTexWrapMode* wrap_t, GXBool* mipmap) {
  const TexObj* t = tobj(obj);
  if (image_ptr) *image_ptr = const_cast<void*>(t->image);
  if (width) *width = t->width;
  if (height) *height = t->height;
  if (format) *format = (GXTexFmt)t->format;
  if (wrap_s) *wrap_s = (GXTexWrapMode)t->wrap_s;
  if (wrap_t) *wrap_t = (GXTexWrapMode)t->wrap_t;
  if (mipmap) *mipmap = t->mipmap;
}

void GXLoadTexObj(const GXTexObj* obj, GXTexMapID id) {
  if ((uint32_t)id >= GX_MAX_TEXMAP || !obj) return;
  if (g.texmap_loaded[id] && std::memcmp(&g.texmap[id], obj, sizeof(TexObj)) == 0) return;  // loaded already
  pu_changed();
  g.texmap[id] = *tobj(obj);
  g.texmap_loaded[id] = true;
  update_texsize(id);
}

void GXInitTlutObj(GXTlutObj* tlut_obj, const void* lut, GXTlutFmt fmt, u16 n_entries) {
  std::memset(tlut_obj, 0, sizeof *tlut_obj);
  TlutObj* t = reinterpret_cast<TlutObj*>(tlut_obj);
  t->lut = lut;
  t->format = (uint32_t)fmt;
  t->entries = n_entries;
}

void GXLoadTlut(const GXTlutObj* tlut_obj, u32 tlut_name) {
  if (tlut_name > GX_BIGTLUT3 || !tlut_obj) return;
  flush();
  StageScope scope(Stage::Textures);
  const TlutObj* t = reinterpret_cast<const TlutObj*>(tlut_obj);
  TlutSlot& s = g.tlut[tlut_name];
  const size_t bytes = (size_t)t->entries * 2;
  s.data.assign(static_cast<const uint8_t*>(t->lut), static_cast<const uint8_t*>(t->lut) + (t->lut ? bytes : 0));
  s.format = t->format;
  s.entries = t->lut ? t->entries : 0;
  s.hash = tex::hash_bytes(s.data.data(), s.data.size(), 0x544C5554ull + s.format);
}

u32 GXGetTexBufferSize(u16 width, u16 height, u32 format, GXBool mipmap, u8 max_lod) {
  int levels = 1;
  if (mipmap) levels = std::clamp<int>(max_lod, 1, tex::max_levels(width, height));
  return tex::image_bytes(format, width, height, levels);
}

void GXInvalidateTexAll(void) {
  flush();
  g.tex_epoch++;
}

void GXInitTexCacheRegion(GXTexRegion* region, GXBool, u32, GXTexCacheSize, u32, GXTexCacheSize) {
  if (region) std::memset(region, 0, sizeof *region);
}

void GXInitTlutRegion(GXTlutRegion* region, u32, u32) {
  if (region) std::memset(region, 0, sizeof *region);
}

GXTexRegionCallback GXSetTexRegionCallback(GXTexRegionCallback f) {
  GXTexRegionCallback old = g.tex_region_cb;
  g.tex_region_cb = f;
  return old;
}

GXTlutRegionCallback GXSetTlutRegionCallback(GXTlutRegionCallback f) {
  GXTlutRegionCallback old = g.tlut_region_cb;
  g.tlut_region_cb = f;
  return old;
}

}  // extern "C"
