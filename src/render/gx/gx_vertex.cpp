// GX vertex specification, immediate mode, display lists and vertex decoding.
//
// Immediate-mode calls (GXPosition3f32, GXColor4u8, ...) append their values to a byte stream in
// host byte order, exactly like the console wrote them to the command FIFO; GXEnd decodes that
// stream with the same decoder that parses draw commands of display lists. Decoded vertices are
// collected into a batch that is drawn when the next state change (or copy / present) happens.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "gx_internal.h"
#include "interp.h"
#include "texdecode.h"
#include "../render.h"

namespace fzgx::render::gx {

namespace {

// ---- decoder plans ---------------------------------------------------------------------------
//
// A plan describes one vertex of a vertex format as it appears in the stream: for every attribute
// the byte offset of its data (direct) or of its index (indexed) inside the vertex record and the
// routine that converts it. Plans are rebuilt when GXSetVtxDesc / GXSetVtxAttrFmt change the layout.

struct Step;
using StepFn = void (*)(const Step& s, const uint8_t* rec, GpuVertex& v);

struct Step {
  uint8_t attr = 0;     // GXAttr
  uint8_t mode = 0;     // GXAttrType
  uint8_t type = 0;     // GXCompType
  uint8_t ncomp = 0;    // components per element (normals: 3 per vector)
  uint8_t nvec = 1;     // normals: 1 or 3 (NBT)
  uint8_t nidx = 1;     // indices in the stream (NBT3 indexed: 3)
  uint16_t offset = 0;  // byte offset of the data / index in the vertex record
  float scale = 1.0f;   // 1 / 2^frac
  StepFn fn = nullptr;
};

struct Plan {
  uint32_t version = 0;
  uint32_t size = 0;  // bytes per vertex in the stream
  std::vector<Step> steps;
};

Plan g_plans[GX_MAX_VTXFMT];

uint32_t comp_size(uint8_t type) {
  switch (type) {
    case GX_U8: case GX_S8: return 1;
    case GX_U16: case GX_S16: return 2;
    default: return 4;
  }
}

uint32_t color_size(uint8_t type) {
  switch (type) {
    case GX_RGB565: case GX_RGBA4: return 2;
    case GX_RGB8: case GX_RGBA6: return 3;
    default: return 4;
  }
}

inline uint16_t rd16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return v;
}

template <int TYPE>
inline float rd(const uint8_t* p) {
  if constexpr (TYPE == GX_U8) {
    return (float)p[0];
  } else if constexpr (TYPE == GX_S8) {
    return (float)(int8_t)p[0];
  } else if constexpr (TYPE == GX_U16) {
    return (float)rd16(p);
  } else if constexpr (TYPE == GX_S16) {
    return (float)(int16_t)rd16(p);
  } else {
    float f;
    std::memcpy(&f, p, 4);
    return f;
  }
}

template <int TYPE>
constexpr int csize() {
  return TYPE == GX_U8 || TYPE == GX_S8 ? 1 : (TYPE == GX_U16 || TYPE == GX_S16 ? 2 : 4);
}

inline float rd_comp(uint8_t type, const uint8_t* p) {
  switch (type) {
    case GX_U8: return rd<GX_U8>(p);
    case GX_S8: return rd<GX_S8>(p);
    case GX_U16: return rd<GX_U16>(p);
    case GX_S16: return rd<GX_S16>(p);
    default: return rd<GX_F32>(p);
  }
}

inline uint8_t e4(uint32_t v) { return (uint8_t)(v * 17); }
inline uint8_t e5(uint32_t v) { return (uint8_t)((v << 3) | (v >> 2)); }
inline uint8_t e6(uint32_t v) { return (uint8_t)((v << 2) | (v >> 4)); }

void rd_color(uint8_t type, const uint8_t* p, uint8_t out[4]) {
  switch (type) {
    case GX_RGB565: {
      const uint16_t v = rd16(p);
      out[0] = e5(v >> 11), out[1] = e6((v >> 5) & 63), out[2] = e5(v & 31), out[3] = 255;
      break;
    }
    case GX_RGB8: out[0] = p[0], out[1] = p[1], out[2] = p[2], out[3] = 255; break;
    case GX_RGBX8: out[0] = p[0], out[1] = p[1], out[2] = p[2], out[3] = 255; break;
    case GX_RGBA4: {
      const uint16_t v = rd16(p);
      out[0] = e4(v >> 12), out[1] = e4((v >> 8) & 15), out[2] = e4((v >> 4) & 15), out[3] = e4(v & 15);
      break;
    }
    case GX_RGBA6: {
      const uint32_t v = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
      out[0] = e6(v >> 18), out[1] = e6((v >> 12) & 63), out[2] = e6((v >> 6) & 63), out[3] = e6(v & 63);
      break;
    }
    default: out[0] = p[0], out[1] = p[1], out[2] = p[2], out[3] = p[3]; break;
  }
}

// Element data of an attribute: in the record (direct) or in its array (indexed); null when the
// attribute is indexed but no array is set (the vertex keeps the default value).
template <int MODE>
inline const uint8_t* element(const Step& s, const uint8_t* rec) {
  if constexpr (MODE == GX_DIRECT) {
    return rec + s.offset;
  } else {
    const uint32_t idx = MODE == GX_INDEX8 ? rec[s.offset] : rd16(rec + s.offset);
    const ArrayDesc& arr = g.arrays[s.attr];
    return arr.base ? arr.base + (size_t)idx * arr.stride : nullptr;
  }
}

template <int MODE, int TYPE, int N>
void op_pos(const Step& s, const uint8_t* rec, GpuVertex& v) {
  const uint8_t* p = element<MODE>(s, rec);
  if (!p) return;
  for (int c = 0; c < N; c++) v.pos[c] = rd<TYPE>(p + c * csize<TYPE>()) * s.scale;
}

template <int MODE, int TYPE, int N>
void op_tex(const Step& s, const uint8_t* rec, GpuVertex& v) {
  const uint8_t* p = element<MODE>(s, rec);
  if (!p) return;
  float* t = v.tex[s.attr - GX_VA_TEX0];
  for (int c = 0; c < N; c++) t[c] = rd<TYPE>(p + c * csize<TYPE>()) * s.scale;
}

// Normals with one index (or direct data) for all their vectors.
template <int MODE, int TYPE>
void op_nrm(const Step& s, const uint8_t* rec, GpuVertex& v) {
  const uint8_t* p = element<MODE>(s, rec);
  if (!p) return;
  float* dst[3] = {v.nrm, v.bin, v.tan};
  for (int vec = 0; vec < s.nvec; vec++)
    for (int c = 0; c < 3; c++) dst[vec][c] = rd<TYPE>(p + (vec * 3 + c) * csize<TYPE>()) * s.scale;
}

// NBT3: three indices; the binormal / tangent indices address the 2nd / 3rd vector of their element.
void op_nrm3(const Step& s, const uint8_t* rec, GpuVertex& v) {
  const ArrayDesc& arr = g.arrays[s.attr];
  const uint32_t cs = comp_size(s.type);
  const uint8_t* src[3];
  for (int k = 0; k < 3; k++) {
    const uint32_t idx = s.mode == GX_INDEX8 ? rec[s.offset + k] : rd16(rec + s.offset + 2 * k);
    src[k] = arr.base ? arr.base + (size_t)idx * arr.stride + (size_t)cs * 3 * k : nullptr;
  }
  if (!src[0]) return;
  float* dst[3] = {v.nrm, v.bin, v.tan};
  for (int vec = 0; vec < 3; vec++)
    for (int c = 0; c < 3; c++) dst[vec][c] = rd_comp(s.type, src[vec] + c * cs) * s.scale;
}

template <int MODE>
void op_clr(const Step& s, const uint8_t* rec, GpuVertex& v) {
  const uint8_t* p = element<MODE>(s, rec);
  if (!p) return;
  if (s.attr == GX_VA_CLR0) {
    rd_color(s.type, p, v.col0);
    v.mtx[9] |= 1;
  } else {
    rd_color(s.type, p, v.col1);
    v.mtx[9] |= 2;
  }
}

void op_mtxidx(const Step& s, const uint8_t* rec, GpuVertex& v) {
  v.mtx[s.attr] = (uint8_t)(rec[s.offset] & 63);  // PNMTXIDX -> mtx[0], TEXnMTXIDX -> mtx[1 + n]
}

template <int MODE, int TYPE>
StepFn pick_typed(const Step& s) {
  if (s.attr == GX_VA_POS) return s.ncomp == 2 ? &op_pos<MODE, TYPE, 2> : &op_pos<MODE, TYPE, 3>;
  if (s.attr == GX_VA_NRM) return &op_nrm<MODE, TYPE>;
  return s.ncomp == 1 ? &op_tex<MODE, TYPE, 1> : &op_tex<MODE, TYPE, 2>;
}

// The routine of an attribute (one instantiation per mode, component type and count).
template <int MODE>
StepFn pick(const Step& s) {
  if (s.attr == GX_VA_CLR0 || s.attr == GX_VA_CLR1) return &op_clr<MODE>;
  if (s.attr == GX_VA_NRM && s.nidx == 3) return &op_nrm3;
  switch (s.type) {
    case GX_U8: return pick_typed<MODE, GX_U8>(s);
    case GX_S8: return pick_typed<MODE, GX_S8>(s);
    case GX_U16: return pick_typed<MODE, GX_U16>(s);
    case GX_S16: return pick_typed<MODE, GX_S16>(s);
    default: return pick_typed<MODE, GX_F32>(s);  // f32 (and invalid types: 4-byte components)
  }
}

const Plan& plan_for(uint8_t fmt) {
  Plan& p = g_plans[fmt & 7];
  if (p.version == g.vtx_layout_version) return p;
  p.version = g.vtx_layout_version;
  p.steps.clear();
  p.size = 0;
  for (uint32_t a = GX_VA_PNMTXIDX; a <= GX_VA_TEX7; a++) {
    const uint8_t mode = g.vtx_desc[a];
    if (mode == GX_NONE) continue;
    Step s;
    s.attr = (uint8_t)a;
    s.mode = mode;
    s.offset = (uint16_t)p.size;
    const AttrFmt& f = g.vat[fmt & 7][a];
    if (a <= GX_VA_TEX7MTXIDX) {  // matrix indices: always one direct byte
      s.mode = GX_DIRECT;
      s.type = GX_U8;
      s.ncomp = 1;
      s.fn = &op_mtxidx;
      p.size += 1;
      p.steps.push_back(s);
      continue;
    }
    s.type = f.type;
    if (a == GX_VA_POS) {
      s.ncomp = f.cnt == GX_POS_XY ? 2 : 3;
      // the fraction (shift) only applies to the integer formats: float positions are taken as they are (the game's
      // 2D helpers set GX_F32 with frac 8)
      s.scale = f.type == GX_F32 ? 1.0f : std::ldexp(1.0f, -(int)f.frac);
    } else if (a == GX_VA_NRM) {
      s.ncomp = 3;
      const bool nbt = g.nbt || f.cnt != GX_NRM_XYZ;
      s.nvec = nbt ? 3 : 1;
      if (nbt && f.cnt == GX_NRM_NBT3 && mode != GX_DIRECT) s.nidx = 3;
      // normals ignore the frac setting: s8 = 1.6, s16 = 1.14
      s.scale = (f.type == GX_U8 || f.type == GX_S8) ? 1.0f / 64.0f : (f.type == GX_F32 ? 1.0f : 1.0f / 16384.0f);
    } else if (a == GX_VA_CLR0 || a == GX_VA_CLR1) {
      s.ncomp = 1;
    } else {  // texture coordinates
      s.ncomp = f.cnt == GX_TEX_S ? 1 : 2;
      s.scale = f.type == GX_F32 ? 1.0f : std::ldexp(1.0f, -(int)f.frac);  // as for positions
    }
    if (s.mode == GX_DIRECT) {
      if (a == GX_VA_CLR0 || a == GX_VA_CLR1)
        p.size += color_size(s.type);
      else
        p.size += comp_size(s.type) * s.ncomp * s.nvec;
      s.fn = pick<GX_DIRECT>(s);
    } else {
      p.size += (s.mode == GX_INDEX8 ? 1 : 2) * s.nidx;
      s.fn = s.mode == GX_INDEX8 ? pick<GX_INDEX8>(s) : pick<GX_INDEX16>(s);
    }
    p.steps.push_back(s);
  }
  return p;
}

// Vertex before its attributes are applied: matrices from the current state, white colours, +Z normal.
void default_vertex(GpuVertex& v) {
  std::memset(&v, 0, sizeof v);
  v.nrm[2] = 1.0f;
  v.bin[1] = 1.0f;
  v.tan[0] = 1.0f;
  std::memset(v.col0, 255, 4);
  std::memset(v.col1, 255, 4);
  v.mtx[0] = (uint8_t)g.cur_pnmtx;
  for (int i = 0; i < 8; i++) v.mtx[1 + i] = (uint8_t)g.texgen_mtx[i];
}

// ---- batching ------------------------------------------------------------------------------------

// Growable array of plain data that does not initialise new elements (every element is written
// right after it is appended).
template <typename T>
class PodBuffer {
 public:
  PodBuffer() = default;
  PodBuffer(const PodBuffer&) = delete;
  PodBuffer& operator=(const PodBuffer&) = delete;
  ~PodBuffer() { std::free(data_); }
  T* data() { return data_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }
  void clear() { size_ = 0; }
  // Appends n elements (not initialised) and returns the first.
  T* grow(size_t n) {
    if (size_ + n > cap_) {
      size_t c = cap_ ? cap_ * 2 : 4096;
      while (c < size_ + n) c *= 2;
      T* d = static_cast<T*>(std::realloc(data_, c * sizeof(T)));
      if (!d) std::abort();
      data_ = d;
      cap_ = c;
    }
    T* r = data_ + size_;
    size_ += n;
    return r;
  }

 private:
  T* data_ = nullptr;
  size_t size_ = 0, cap_ = 0;
};

struct Batch {
  Topology topo = Topology::Triangles;
  PodBuffer<GpuVertex> verts;
  PodBuffer<uint32_t> idx;
};
Batch g_batch;

Topology topology_of(uint8_t prim) {
  switch (prim) {
    case GX_POINTS: return Topology::Points;
    case GX_LINES: case GX_LINESTRIP: return Topology::Lines;
    default: return Topology::Triangles;
  }
}

// Number of list indices a primitive of n vertices produces.
uint32_t index_count(uint8_t prim, uint32_t n) {
  switch (prim) {
    case GX_POINTS: return n;
    case GX_LINES: return n / 2 * 2;
    case GX_LINESTRIP: return n >= 2 ? (n - 1) * 2 : 0;
    case GX_TRIANGLES: return n / 3 * 3;
    case GX_TRIANGLESTRIP:
    case GX_TRIANGLEFAN: return n >= 3 ? (n - 2) * 3 : 0;
    case GX_QUADS:
    case 0x88: return n / 4 * 6;  // GX_QUADS_2 (same as quads on the console)
    default: return 0;
  }
}

void write_indices(uint8_t prim, uint32_t base, uint32_t n, uint32_t* o) {
  switch (prim) {
    case GX_POINTS:
      for (uint32_t i = 0; i < n; i++) *o++ = base + i;
      break;
    case GX_LINES:
      for (uint32_t i = 0; i + 1 < n; i += 2) o[0] = base + i, o[1] = base + i + 1, o += 2;
      break;
    case GX_LINESTRIP:
      for (uint32_t i = 0; i + 1 < n; i++) o[0] = base + i, o[1] = base + i + 1, o += 2;
      break;
    case GX_TRIANGLES:
      for (uint32_t i = 0; i + 2 < n; i += 3) o[0] = base + i, o[1] = base + i + 1, o[2] = base + i + 2, o += 3;
      break;
    case GX_TRIANGLESTRIP:
      for (uint32_t i = 0; i + 2 < n; i++) {
        if (i & 1)
          o[0] = base + i + 1, o[1] = base + i, o[2] = base + i + 2;
        else
          o[0] = base + i, o[1] = base + i + 1, o[2] = base + i + 2;
        o += 3;
      }
      break;
    case GX_TRIANGLEFAN:
      for (uint32_t i = 1; i + 1 < n; i++) o[0] = base, o[1] = base + i, o[2] = base + i + 1, o += 3;
      break;
    case GX_QUADS:
    case 0x88:
      for (uint32_t i = 0; i + 3 < n; i += 4) {
        o[0] = base + i, o[1] = base + i + 1, o[2] = base + i + 2;
        o[3] = base + i, o[4] = base + i + 2, o[5] = base + i + 3;
        o += 6;
      }
      break;
    default: break;
  }
}

uint32_t used_texture_maps() {
  uint32_t used = 0;
  const uint32_t ntev = g.pu.misc[0];
  for (uint32_t s = 0; s < ntev && s < 16; s++) {
    const uint32_t order = g.pu.stage[s][2];
    const uint32_t map = (order >> 4) & 15;
    if (map < 8) used |= 1u << map;
  }
  const uint32_t nind = g.pu.misc[1];
  for (uint32_t i = 0; i < nind && i < 4; i++) {
    const uint32_t map = g.pu.ind_order[i][1];
    if (map < 8) used |= 1u << map;
  }
  return used;
}

// ---- development: the draw trace (FZGX_DRAW_TRACE=<first>-<last> renderer pictures (frame_number()),
// FZGX_DRAW_PROBE=x,y[;x,y...] native EFB pixels read back after every traced draw, FZGX_DRAW_TRACE_OUT=<file>; added in
// 0.8.1 for P-860). One line per draw: its fixed-function state, TEV stages, textures and the probe
// pixels after it. Off (one getenv at start) unless the variable is set.
struct DrawTrace {
  bool on = false;
  uint64_t first = 0, last = 0;
  int probes[8][2] = {};
  int nprobes = 0;
  FILE* out = nullptr;
  uint64_t frame = 0;
  uint32_t index = 0;
};

DrawTrace& draw_trace() {
  static DrawTrace t = [] {
    DrawTrace d;
    const char* v = std::getenv("FZGX_DRAW_TRACE");
    if (!v || !*v) return d;
    unsigned long long a = 0, b = 0;
    if (std::sscanf(v, "%llu-%llu", &a, &b) < 1) return d;
    d.first = a;
    d.last = b ? b : a;
    d.on = true;
    if (const char* p = std::getenv("FZGX_DRAW_PROBE")) {
      while (*p && d.nprobes < 8) {
        int x = 0, y = 0, n = 0;
        if (std::sscanf(p, "%d,%d%n", &x, &y, &n) < 2) break;
        d.probes[d.nprobes][0] = x, d.probes[d.nprobes][1] = y;
        d.nprobes++;
        p += n;
        if (*p == ';') p++;
      }
    }
    const char* o = std::getenv("FZGX_DRAW_TRACE_OUT");
    d.out = (o && *o) ? std::fopen(o, "w") : nullptr;
    if (!d.out) d.out = stderr;
    return d;
  }();
  return t;
}

void trace_draw_before(const DrawCall& dc) {
  DrawTrace& t = draw_trace();
  const uint64_t f = frame_number();
  if (f != t.frame) t.frame = f, t.index = 0;
  FILE* o = t.out;
  const RasterState& rs = dc.rs;
  std::fprintf(o, "f%llu d%u topo%d n%u cull%d blend%d,%d,%d,lo%d cu%d au%d dsta%d efba%d z%d,%d,%d at%d[%u %u op%u %u %u] "
                  "ntev%u nind%u ntg%u nchan%u vp%.1f,%.1f,%.1f,%.1f sc%d,%d,%d,%d pnmtx%u",
               (unsigned long long)f, t.index, (int)rs.topology, dc.index_count, rs.cull, rs.blend_type, rs.blend_src,
               rs.blend_dst, rs.logic_op, rs.color_update, rs.alpha_update, rs.dst_alpha, rs.efb_alpha, rs.z_enable,
               rs.z_update, rs.z_func, rs.alpha_test, g.pu.alpha_test[0], g.pu.alpha_test[1], g.pu.alpha_test[2],
               g.pu.alpha_test[3], g.pu.pe[3], g.pu.misc[0], g.pu.misc[1], g.vu.counts[1], g.vu.counts[0],
               dc.viewport[0], dc.viewport[1], dc.viewport[2], dc.viewport[3], dc.scissor.x, dc.scissor.y, dc.scissor.w,
               dc.scissor.h, g.cur_pnmtx);
  for (uint32_t s = 0; s < g.pu.misc[0] && s < 16; s++)
    std::fprintf(o, " st%u[%08x %08x %08x %08x]", s, g.pu.stage[s][0], g.pu.stage[s][1], g.pu.stage[s][2],
                 g.pu.stage[s][3]);
  for (int m = 0; m < 8; m++) {
    if (!dc.tex[m]) continue;
    const TexObj& tx = g.texmap[m];
    std::fprintf(o, " tex%d[id%u fmt%u %ux%u img%p mip%u lod%.2f-%.2f wrap%u,%u filt%u,%u", m, (unsigned)dc.tex[m],
                 tx.format, tx.width, tx.height, tx.image, tx.mipmap, tx.min_lod, tx.max_lod, tx.wrap_s, tx.wrap_t,
                 tx.min_filter, tx.mag_filter);
    const TlutSlot* tl = nullptr;
    if (tex::is_palette_format(tx.format)) {
      tl = &g.tlut[std::min<uint32_t>(tx.tlut_name, 19)];
      std::fprintf(o, " tlut%u fmt%u n%u", tx.tlut_name, tl->format, tl->entries);
    }
    const bool copy = efb_copy_at(tx.image) == dc.tex[m];
    if (copy) std::fprintf(o, " EFBCOPY");
    std::fprintf(o, "]");
    // FZGX_DRAW_TRACE_TEX=<folder>: level 0 of every traced texture decoded on the CPU, once per texture id
    static const char* tex_dir = std::getenv("FZGX_DRAW_TRACE_TEX");
    static std::vector<uint32_t> dumped;
    if (tex_dir && *tex_dir && !copy && tx.image &&
        std::find(dumped.begin(), dumped.end(), (uint32_t)dc.tex[m]) == dumped.end()) {
      dumped.push_back((uint32_t)dc.tex[m]);
      std::vector<uint8_t> rgba((size_t)tx.width * tx.height * 4);
      tex::decode(tx.format, static_cast<const uint8_t*>(tx.image), tx.width, tx.height, rgba.data(),
                  tl ? tl->data.data() : nullptr, tl ? tl->entries : 0, tl ? tl->format : 0);
      char name[512];
      std::snprintf(name, sizeof name, "%s/tex_%u_fmt%u_%ux%u.png", tex_dir, (unsigned)dc.tex[m], tx.format, tx.width,
                    tx.height);
      write_png(name, rgba.data(), tx.width, tx.height);
      // the raw bytes too (level 0)
      std::snprintf(name, sizeof name, "%s/tex_%u.bin", tex_dir, (unsigned)dc.tex[m]);
      if (FILE* b = std::fopen(name, "wb")) {
        std::fwrite(tx.image, 1, tex::level_bytes(tx.format, tx.width, tx.height), b);
        std::fclose(b);
      }
    }
  }
  std::fprintf(o, " k[%d,%d,%d,%d] r0[%d,%d,%d,%d] r1[%d,%d,%d,%d] r2[%d,%d,%d,%d]", g.pu.konst[0][0], g.pu.konst[0][1],
               g.pu.konst[0][2], g.pu.konst[0][3], g.pu.regs[1][0], g.pu.regs[1][1], g.pu.regs[1][2], g.pu.regs[1][3],
               g.pu.regs[2][0], g.pu.regs[2][1], g.pu.regs[2][2], g.pu.regs[2][3], g.pu.regs[3][0], g.pu.regs[3][1],
               g.pu.regs[3][2], g.pu.regs[3][3]);
}

void trace_draw_after(Backend* be) {
  DrawTrace& t = draw_trace();
  FILE* o = t.out;
  for (int i = 0; i < t.nprobes; i++) {
    uint8_t c[4] = {};
    const bool ok = be->peek_color(t.probes[i][0], t.probes[i][1], c);
    std::fprintf(o, " p%d=%s%02x%02x%02x%02x", i, ok ? "" : "!", c[0], c[1], c[2], c[3]);
  }
  std::fprintf(o, "\n");
  t.index++;
}

}  // namespace

size_t vertex_size(uint8_t vtxfmt) { return plan_for(vtxfmt).size; }

void flush() {
  Batch& b = g_batch;
  if (b.idx.empty()) {
    b.verts.clear();
    return;
  }
  Backend* be = backend();
  if (!be) {
    b.verts.clear();
    b.idx.clear();
    return;
  }
  StageScope scope(Stage::Draws);
  DrawCall dc;
  RasterState& rs = dc.rs;
  rs.topology = b.topo;
  rs.cull = g.cull;
  rs.blend_type = g.blend_type;
  rs.blend_src = g.blend_src;
  rs.blend_dst = g.blend_dst;
  rs.logic_op = g.logic_op;
  rs.efb_alpha = g.pixel_fmt == GX_PF_RGBA6_Z24;
  rs.color_update = g.color_update;
  rs.alpha_update = g.alpha_update && rs.efb_alpha;
  rs.dst_alpha = g.dst_alpha_enable && rs.alpha_update;
  rs.z_enable = g.z_enable;
  rs.z_update = g.z_update;
  rs.z_func = g.z_func;
  {
    const uint32_t* at = g.pu.alpha_test;
    const uint32_t op = at[2];
    // the test can only fail if one of the comparisons can be false
    const bool c0_always = at[0] == GX_ALWAYS, c1_always = at[3] == GX_ALWAYS;
    const bool c0_never = at[0] == GX_NEVER, c1_never = at[3] == GX_NEVER;
    bool trivial = false;
    if (op == GX_AOP_AND) trivial = c0_always && c1_always;
    else if (op == GX_AOP_OR) trivial = c0_always || c1_always;
    else if (op == GX_AOP_XOR) trivial = (c0_always && c1_never) || (c0_never && c1_always);
    else trivial = (c0_always && c1_always) || (c0_never && c1_never);
    rs.alpha_test = !trivial;
  }
  rs.z_texture = g.ztex_op != GX_ZT_DISABLE;
  dc.vertices = b.verts.data();
  dc.vertex_count = (uint32_t)b.verts.size();
  dc.indices = b.idx.data();
  dc.index_count = (uint32_t)b.idx.size();
  dc.vu = &g.vu;
  dc.vu_version = g.vu_version;
  dc.pu = &g.pu;
  dc.pu_version = g.pu_version;
  // viewport and scissor (scissor box offset shifts both into the EFB)
  const float ox = (float)g.scissor_offset[0], oy = (float)g.scissor_offset[1];
  dc.viewport[0] = g.viewport[0] - ox;
  dc.viewport[1] = g.viewport[1] - oy;
  dc.viewport[2] = g.viewport[2];
  dc.viewport[3] = g.viewport[3];
  dc.viewport[4] = g.viewport[4];
  dc.viewport[5] = g.viewport[5];
  int sx0 = (int)g.scissor[0] - g.scissor_offset[0], sy0 = (int)g.scissor[1] - g.scissor_offset[1];
  int sx1 = sx0 + (int)g.scissor[2], sy1 = sy0 + (int)g.scissor[3];
  sx0 = std::max(sx0, 0), sy0 = std::max(sy0, 0);
  sx1 = std::min(sx1, 640), sy1 = std::min(sy1, 528);
  dc.scissor = {sx0, sy0, std::max(0, sx1 - sx0), std::max(0, sy1 - sy0)};
  resolve_textures(dc, used_texture_maps());
  Stats& st = stats_mut();
  st.batches++;
  st.vertices += dc.vertex_count;
  if (dc.scissor.w > 0 && dc.scissor.h > 0 && dc.viewport[2] != 0.0f && dc.viewport[3] != 0.0f) {
    const bool traced = draw_trace().on && frame_number() >= draw_trace().first && frame_number() <= draw_trace().last;
    if (traced) trace_draw_before(dc);
    be->draw(dc);
    if (traced) trace_draw_after(be);
    if (interp::g_recording) interp::record_draw(dc);  // frame interpolation (docs/FRAMERATE.md)
  }
  b.verts.clear();
  b.idx.clear();
  if (interp::g_pacing_hook) interp::g_pacing_hook();  // frame pacing: a present may be due (render.h)
}

void submit_vertices(uint8_t prim, uint8_t vtxfmt, uint16_t nverts, const uint8_t* data, size_t size) {
  StageScope scope(Stage::Vertices);
  const Plan& plan = plan_for(vtxfmt);
  if (!nverts || !plan.size) return;
  uint32_t n = nverts;
  if ((size_t)n * plan.size > size) n = (uint32_t)(size / plan.size);
  stats_mut().draws++;
  if (!n) return;
  const Topology topo = topology_of(prim);
  if (topo == Topology::Triangles && g.cull == GX_CULL_ALL) return;
  Batch& b = g_batch;
  if (!b.idx.empty() && b.topo != topo) flush();
  b.topo = topo;
  const uint32_t base = (uint32_t)b.verts.size();
  GpuVertex* out = b.verts.grow(n);
  GpuVertex tmpl;
  default_vertex(tmpl);
  const Step* steps = plan.steps.data();
  const size_t nsteps = plan.steps.size();
  for (uint32_t i = 0; i < n; i++) {
    GpuVertex& v = out[i];
    std::memcpy(&v, &tmpl, sizeof v);
    const uint8_t* rec = data + (size_t)i * plan.size;
    for (size_t k = 0; k < nsteps; k++) steps[k].fn(steps[k], rec, v);
  }
  const uint32_t ni = index_count(prim, n);
  if (ni) write_indices(prim, base, n, b.idx.grow(ni));
  // keep batches reasonably small
  if (b.verts.size() > 60000) flush();
}

// ---- display lists -------------------------------------------------------------------------------

namespace {

inline uint32_t rd32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

// XF memory write (matrix data only; registers above 0x1000 are not modelled)
void xf_write(uint32_t addr, const float* vals, uint32_t n) {
  for (uint32_t i = 0; i < n; i++, addr++) {
    if (addr < 0x400) {
      g.xf_pos[addr >> 2][addr & 3] = vals[i];
      if ((addr >> 2) < 68) g.vu.posmtx[addr >> 2][addr & 3] = vals[i];
    } else if (addr < 0x460) {
      g.xf_nrm[addr - 0x400] = vals[i];
      reinterpret_cast<float*>(g.vu.nrmmtx)[addr - 0x400] = vals[i];
    } else if (addr >= 0x500 && addr < 0x600) {
      g.xf_post[(addr - 0x500) >> 2][addr & 3] = vals[i];
      g.vu.postmtx[(addr - 0x500) >> 2][addr & 3] = vals[i];
    } else {
      stats_mut().unknown_dl_commands++;
      return;
    }
  }
}

}  // namespace

void run_display_list(const uint8_t* p, uint32_t size) {
  const uint8_t* end = p + size;
  while (p < end) {
    const uint8_t op = *p;
    if (op >= 0x80 && op <= 0xBF) {  // draw
      if (end - p < 3) break;
      const uint16_t n = rd16(p + 1);
      const uint8_t fmt = op & 7, prim = op & 0xF8;
      const size_t bytes = (size_t)n * vertex_size(fmt);
      const size_t avail = (size_t)(end - p - 3);
      submit_vertices(prim, fmt, n, p + 3, std::min(bytes, avail));
      p += 3 + std::min(bytes, avail);
      continue;
    }
    switch (op) {
      case 0x00:  // NOP
      case 0x48:  // invalidate vertex cache
        p += 1;
        break;
      case 0x08:  // load CP register: not modelled
        stats_mut().unknown_dl_commands++;
        p += 6;
        break;
      case 0x10: {  // load XF: u32 (count - 1) << 16 | address, then the values
        if (end - p < 5) return;
        const uint32_t hdr = rd32(p + 1);
        const uint32_t n = (hdr >> 16) + 1, addr = hdr & 0xFFFF;
        if ((size_t)(end - p) < 5 + (size_t)n * 4) return;
        std::vector<float> vals(n);
        std::memcpy(vals.data(), p + 5, n * 4);
        flush();
        xf_write(addr, vals.data(), n);
        g.vu_version++;
        p += 5 + n * 4;
        break;
      }
      case 0x20: case 0x28: case 0x30: case 0x38: {  // indexed XF load from GX_POS/NRM/TEX_MTX_ARRAY, GX_LIGHT_ARRAY
        if (end - p < 5) return;
        const uint32_t v = rd32(p + 1);
        const uint32_t index = v >> 16, n = ((v >> 12) & 15) + 1, addr = v & 0xFFF;
        const ArrayDesc& arr = g.arrays[GX_POS_MTX_ARRAY + ((op - 0x20) >> 3)];
        if (arr.base) {
          float vals[16];
          std::memcpy(vals, arr.base + (size_t)index * arr.stride, n * 4);
          flush();
          xf_write(addr, vals, n);
          g.vu_version++;
        }
        p += 5;
        break;
      }
      case 0x40:  // call display list: 32-bit console addresses cannot be followed
        stats_mut().unknown_dl_commands++;
        p += 9;
        break;
      case 0x44:  // metrics
        p += 1;
        break;
      case 0x61:  // load BP register: not modelled
        stats_mut().unknown_dl_commands++;
        p += 5;
        break;
      default:
        stats_mut().unknown_dl_commands++;
        return;  // unknown command: length unknown, stop
    }
  }
}

}  // namespace fzgx::render::gx

using namespace fzgx::render;
using namespace fzgx::render::gx;

// ---- immediate mode stream -------------------------------------------------------------------------

namespace {

struct Immediate {
  bool active = false;
  uint8_t prim = 0, fmt = 0;
  uint16_t nverts = 0;
  size_t expected = 0;  // bytes of vertex data announced by GXBegin
  std::vector<uint8_t> data;
};
Immediate g_imm;

// On the console GXEnd is an empty inline: the GPU draws as soon as the vertex count given to GXBegin
// has arrived, and the game's code relies on that (it never calls GXEnd). Do the same here.
void imm_complete_check();

template <typename T>
inline void imm_put(T v) {
  const size_t o = g_imm.data.size();
  g_imm.data.resize(o + sizeof(T));
  std::memcpy(&g_imm.data[o], &v, sizeof(T));
  if (g_imm.active && g_imm.expected && g_imm.data.size() >= g_imm.expected) imm_complete_check();
}

inline void imm_bytes(std::initializer_list<uint8_t> b) {
  g_imm.data.insert(g_imm.data.end(), b);
  if (g_imm.active && g_imm.expected && g_imm.data.size() >= g_imm.expected) imm_complete_check();
}

}  // namespace

extern "C" {

// Vertex formats, arrays and the current matrix only matter while vertices are decoded (at submission), so they do
// not end the pending batch.
void GXSetVtxDesc(GXAttr attr, GXAttrType type) {
  if (attr == GX_VA_NBT) {
    g.vtx_desc[GX_VA_NRM] = (uint8_t)type;
    g.nbt = type != GX_NONE;
  } else if (attr < GX_VA_MAX_ATTR && attr <= GX_VA_TEX7) {
    g.vtx_desc[attr] = (uint8_t)type;
    if (attr == GX_VA_NRM) g.nbt = false;
  }
  g.vtx_layout_version++;
}

void GXSetVtxDescv(const GXVtxDescList* list) {
  for (; list && list->attr != GX_VA_NULL; list++) GXSetVtxDesc(list->attr, list->type);
}

void GXClearVtxDesc(void) {
  std::memset(g.vtx_desc, 0, sizeof g.vtx_desc);
  g.vtx_desc[GX_VA_POS] = GX_DIRECT;  // the console library keeps the position enabled
  g.nbt = false;
  g.vtx_layout_version++;
}

void GXSetVtxAttrFmt(GXVtxFmt vtxfmt, GXAttr attr, GXCompCnt cnt, GXCompType type, u8 frac) {
  if (vtxfmt >= GX_MAX_VTXFMT) return;
  if (attr == GX_VA_NBT) {
    attr = GX_VA_NRM;
    if (cnt == GX_NRM_XYZ) cnt = GX_NRM_NBT;
  }
  if (attr >= GX_VA_MAX_ATTR) return;
  g.vat[vtxfmt][attr] = {(uint8_t)cnt, (uint8_t)type, (uint8_t)(frac & 31)};
  g.vtx_layout_version++;
}

void GXSetVtxAttrFmtv(GXVtxFmt vtxfmt, const GXVtxAttrFmtList* list) {
  for (; list && list->attr != GX_VA_NULL; list++) GXSetVtxAttrFmt(vtxfmt, list->attr, list->cnt, list->type, list->frac);
}

void GXSetArray(GXAttr attr, const void* base_ptr, u8 stride) {
  if (attr == GX_VA_NBT) attr = GX_VA_NRM;
  if (attr < GX_VA_POS || attr > GX_LIGHT_ARRAY) return;
  g.arrays[attr] = {(const uint8_t*)base_ptr, stride};
}

void GXInvalidateVtxCache(void) {}

void GXBegin(GXPrimitive type, GXVtxFmt vtxfmt, u16 nverts) {
  if (g_imm.active) GXEnd();
  g_imm.active = true;
  g_imm.prim = (uint8_t)type;
  g_imm.fmt = (uint8_t)(vtxfmt & 7);
  g_imm.nverts = nverts;
  g_imm.expected = (size_t)nverts * vertex_size(g_imm.fmt);
  g_imm.data.clear();
  g_imm.data.reserve(g_imm.expected);
}

void GXEnd(void) {
  if (!g_imm.active) return;
  g_imm.active = false;
  if (g.dl_base) {  // recording a display list: store the draw command instead of drawing
    const size_t need = 3 + g_imm.data.size();
    if (g.dl_pos + need > g.dl_size) {
      g.dl_overflow = true;
      return;
    }
    uint8_t* d = g.dl_base + g.dl_pos;
    d[0] = (uint8_t)(g_imm.prim | g_imm.fmt);
    std::memcpy(d + 1, &g_imm.nverts, 2);
    std::memcpy(d + 3, g_imm.data.data(), g_imm.data.size());
    g.dl_pos += (uint32_t)need;
    return;
  }
  submit_vertices(g_imm.prim, g_imm.fmt, g_imm.nverts, g_imm.data.data(), g_imm.data.size());
}

void GXPosition3f32(f32 x, f32 y, f32 z) {
  imm_put(x);
  imm_put(y);
  imm_put(z);
}
void GXPosition3s16(s16 x, s16 y, s16 z) {
  imm_put(x);
  imm_put(y);
  imm_put(z);
}
void GXPosition2f32(f32 x, f32 y) {
  imm_put(x);
  imm_put(y);
}
void GXPosition2s16(s16 x, s16 y) {
  imm_put(x);
  imm_put(y);
}
void GXPosition1x16(u16 index) { imm_put(index); }
void GXPosition1x8(u8 index) { imm_put(index); }
void GXNormal3f32(f32 x, f32 y, f32 z) {
  imm_put(x);
  imm_put(y);
  imm_put(z);
}
void GXNormal3s16(s16 x, s16 y, s16 z) {
  imm_put(x);
  imm_put(y);
  imm_put(z);
}
void GXNormal1x16(u16 index) { imm_put(index); }
void GXNormal1x8(u8 index) { imm_put(index); }
void GXColor4u8(u8 r, u8 g_, u8 b, u8 a) { imm_bytes({r, g_, b, a}); }
void GXColor3u8(u8 r, u8 g_, u8 b) { imm_bytes({r, g_, b}); }
// colour channels are byte streams (R, G, B, A), like the console wrote the big-endian word
void GXColor1u32(u32 rgba) { imm_bytes({(uint8_t)(rgba >> 24), (uint8_t)(rgba >> 16), (uint8_t)(rgba >> 8), (uint8_t)rgba}); }
void GXColor1x16(u16 index) { imm_put(index); }
void GXColor1x8(u8 index) { imm_put(index); }
void GXTexCoord2f32(f32 s, f32 t) {
  imm_put(s);
  imm_put(t);
}
void GXTexCoord2s16(s16 s, s16 t) {
  imm_put(s);
  imm_put(t);
}
void GXTexCoord2u8(u8 s, u8 t) { imm_bytes({s, t}); }
void GXTexCoord1x16(u16 index) { imm_put(index); }
void GXTexCoord1x8(u8 index) { imm_put(index); }
void GXMatrixIndex1x8(u8 index) { imm_put(index); }

void GXBeginDisplayList(void* list, u32 size) {
  flush();
  g.dl_base = (uint8_t*)list;
  g.dl_size = size;
  g.dl_pos = 0;
  g.dl_overflow = false;
}

u32 GXEndDisplayList(void) {
  if (g_imm.active) GXEnd();
  if (!g.dl_base) return 0;
  uint32_t n = g.dl_pos;
  // pad with NOPs to a multiple of 32 bytes like the console library
  while ((n & 31) && n < g.dl_size) g.dl_base[n++] = 0;
  const bool overflow = g.dl_overflow || (n & 31);
  g.dl_base = nullptr;
  g.dl_size = g.dl_pos = 0;
  return overflow ? 0 : n;
}

void GXCallDisplayList(const void* list, u32 nbytes) {
  if (!list || !nbytes) return;
  StageScope scope(Stage::Vertices);
  stats_mut().dl_calls++;
  run_display_list((const uint8_t*)list, nbytes);
}

}  // extern "C"

namespace {
void imm_complete_check() { GXEnd(); }
}  // namespace
