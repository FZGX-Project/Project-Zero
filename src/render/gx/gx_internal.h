// Internal state of the GX front end. Every GX API function updates this state; draws snapshot it
// into the uniform blocks (written directly by the setters) and a RasterState.
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../backend.h"
#include "dolphin/gx.h"
#include "uniforms.h"

namespace fzgx::render::gx {

// Contents of the opaque GXTexObj / GXTlutObj / GXLightObj of gx.h.
struct TexObj {
  uint32_t magic;
  uint16_t width, height;
  const void* image;
  uint32_t format;     // GXTexFmt or GXCITexFmt
  uint32_t tlut_name;  // CI formats
  float min_lod, max_lod, lod_bias;
  uint8_t wrap_s, wrap_t, mipmap, min_filter, mag_filter, bias_clamp, edge_lod, max_aniso;
  uint8_t is_ci;
};
static_assert(sizeof(TexObj) <= sizeof(GXTexObj), "TexObj must fit into GXTexObj");
constexpr uint32_t kTexObjMagic = 0x54584F42;  // "TXOB"

struct TlutObj {
  const void* lut;
  uint32_t format;
  uint32_t entries;
};
static_assert(sizeof(TlutObj) <= sizeof(GXTlutObj), "TlutObj must fit into GXTlutObj");

struct LightObj {
  uint8_t color[4];
  float a[3];    // cos attenuation
  float k[3];    // distance attenuation
  float pos[3];
  float dir[3];  // stored negated like the console library (GXInitLightDir)
};
static_assert(sizeof(LightObj) <= sizeof(GXLightObj), "LightObj must fit into GXLightObj");

struct FifoObj {
  void* base;
  uint32_t size;
  void* read;
  void* write;
};
static_assert(sizeof(FifoObj) <= sizeof(GXFifoObj), "FifoObj must fit into GXFifoObj");

struct AttrFmt {
  uint8_t cnt = 0, type = 0, frac = 0;
};

struct ArrayDesc {
  const uint8_t* base = nullptr;
  uint32_t stride = 0;
};

// Palette loaded into a TMEM TLUT slot (GXLoadTlut copies it, like the hardware does).
struct TlutSlot {
  std::vector<uint8_t> data;  // big-endian 16-bit entries
  uint32_t format = 0;
  uint32_t entries = 0;
  uint64_t hash = 0;
};

struct State {
  bool initialized = false;

  // ---- vertex format
  uint8_t vtx_desc[GX_VA_MAX_ATTR] = {};  // GXAttrType per attribute (GX_VA_NBT is folded into GX_VA_NRM)
  bool nbt = false;                       // normal attribute carries normal, binormal, tangent
  AttrFmt vat[GX_MAX_VTXFMT][GX_VA_MAX_ATTR];
  ArrayDesc arrays[GX_VA_MAX_ATTR];       // GX_VA_POS..GX_VA_TEX7 and GX_POS_MTX_ARRAY..GX_LIGHT_ARRAY
  uint32_t vtx_layout_version = 1;        // bumps when desc/vat change (decoder plans are cached on it)

  // ---- transform
  float xf_pos[256][4] = {};  // pos/tex matrix memory (all 256 rows; rows 0..67 go to the GPU)
  float xf_nrm[128] = {};     // normal matrix memory (96 used)
  float xf_post[64][4] = {};
  uint32_t cur_pnmtx = 0;
  uint32_t texgen_mtx[8] = {};  // matrix row of each texgen when the vertex has no TEXnMTXIDX
  uint32_t proj_type = GX_ORTHOGRAPHIC;
  float proj[6] = {};
  float viewport[6] = {0, 0, 640, 480, 0, 1};
  uint32_t scissor[4] = {0, 0, 640, 480};
  int32_t scissor_offset[2] = {0, 0};
  uint8_t cull = GX_CULL_BACK;
  bool coplanar = false;
  uint8_t clip_mode = GX_CLIP_ENABLE;
  uint8_t line_width = 6, point_size = 6;
  uint8_t line_tex_offset = 0, point_tex_offset = 0;
  uint8_t tex_offset_enable[8] = {};  // bit0 lines, bit1 points

  // ---- textures
  TexObj texmap[8] = {};
  bool texmap_loaded[8] = {};
  TlutSlot tlut[20];
  uint64_t tex_epoch = 1;  // bumps on GXInvalidateTexAll

  // ---- pixel engine (fixed function part)
  uint8_t blend_type = GX_BM_NONE, blend_src = GX_BL_ONE, blend_dst = GX_BL_ZERO, logic_op = GX_LO_CLEAR;
  bool color_update = true, alpha_update = true;
  bool z_enable = true, z_update = true;
  uint8_t z_func = GX_LEQUAL;
  bool z_comp_before_tex = true;
  uint8_t pixel_fmt = GX_PF_RGB8_Z24, z_fmt = GX_ZC_LINEAR;
  bool dither = true;
  bool dst_alpha_enable = false;
  uint8_t dst_alpha = 0;
  uint8_t alpha_read = GX_READ_FF;
  uint8_t ztex_op = GX_ZT_DISABLE;

  // ---- copies
  uint16_t disp_src[4] = {0, 0, 640, 480};
  uint16_t disp_dst[2] = {640, 480};
  float disp_yscale = 1.0f;
  uint16_t tex_src[4] = {0, 0, 640, 480};
  uint16_t tex_dst[2] = {640, 480};
  uint32_t tex_copy_fmt = GX_TF_RGBA8;
  bool tex_copy_mip = false;
  uint8_t clear_color[4] = {0, 0, 0, 0};
  uint32_t clear_z = 0xFFFFFF;
  bool copy_aa = false;
  bool copy_vf = false;
  uint8_t copy_vfilter[7] = {0, 0, 21, 22, 21, 0, 0};
  uint8_t copy_gamma = GX_GM_1_0;
  uint8_t copy_clamp = GX_CLAMP_TOP | GX_CLAMP_BOTTOM;
  uint32_t frame2field = 0;

  // ---- uniform blocks (written directly by the setters)
  VertexUniforms vu = {};
  PixelUniforms pu = {};
  uint64_t vu_version = 1, pu_version = 1;

  // ---- sync / fifo bookkeeping
  FifoObj fifo = {};
  GXFifoObj* cpu_fifo = nullptr;
  GXFifoObj* gp_fifo = nullptr;
  uint16_t draw_sync_token = 0;
  GXDrawSyncCallback draw_sync_cb = nullptr;
  GXDrawDoneCallback draw_done_cb = nullptr;
  GXTexRegionCallback tex_region_cb = nullptr;
  GXTlutRegionCallback tlut_region_cb = nullptr;

  // ---- display list recording
  uint8_t* dl_base = nullptr;
  uint32_t dl_size = 0, dl_pos = 0;
  bool dl_overflow = false;
};

extern State g;

// ---- helpers shared by the gx_*.cpp files
Backend* backend();   // null until fzgx::render::init succeeded
Stats& stats_mut();
void run_interrupt(void (*fn)(uint16_t), uint16_t token);
void run_interrupt_done(GXDrawDoneCallback fn);
// Called by GXCopyDisp: a new picture exists (present() will show it).
void on_display_copy(const void* xfb);
// GXCopyDisp: the aspect its picture is shown at (render.h set_display_aspect), and, between the copy and its clear,
// a change of the EFB's size that waited for the end of the frame (render.h set_internal_scale / set_wide_aspect).
float copy_aspect();
void apply_pending_efb_size();
// Display copies made so far (the texture cache validates memory at most once per frame).
uint64_t frame_number();

// Development timing (render.h set_timing): exclusive CPU time per stage. A StageScope charges the time
// until it ends to `stage`; the enclosing stage resumes afterwards.
namespace timing {
extern bool g_enabled;
int enter(Stage stage);  // returns the previous stage (-1: none)
void leave(int previous);
Timing& mut();
}  // namespace timing
class StageScope {
 public:
  explicit StageScope(Stage stage) : prev_(timing::g_enabled ? timing::enter(stage) : -2) {}
  ~StageScope() {
    if (prev_ != -2) timing::leave(prev_);
  }
  StageScope(const StageScope&) = delete;
  StageScope& operator=(const StageScope&) = delete;

 private:
  int prev_;
};

// Flushes the pending batch of draws (call before every state change that affects drawing).
void flush();
inline void vu_changed() { flush(); g.vu_version++; }
inline void pu_changed() { flush(); g.pu_version++; }
inline void raster_changed() { flush(); }
// For setters that store a value which may equal the current one (the game sets most state again for every
// model and material): only a real change ends the pending batch. `dst` lies in g.vu / g.pu / g.
inline void vu_write(void* dst, const void* src, size_t n) {
  if (std::memcmp(dst, src, n) == 0) return;
  vu_changed();
  std::memcpy(dst, src, n);
}
inline void pu_write(void* dst, const void* src, size_t n) {
  if (std::memcmp(dst, src, n) == 0) return;
  pu_changed();
  std::memcpy(dst, src, n);
}
template <typename T>
inline void vu_set(T& dst, const T& v) {
  vu_write(&dst, &v, sizeof(T));
}
template <typename T>
inline void pu_set(T& dst, const T& v) {
  pu_write(&dst, &v, sizeof(T));
}
template <typename T>
inline void raster_set(T& dst, const T& v) {
  if (std::memcmp(&dst, &v, sizeof(T)) == 0) return;
  flush();
  dst = v;
}

// Vertex submission (gx_vertex.cpp)
void submit_vertices(uint8_t prim, uint8_t vtxfmt, uint16_t nverts, const uint8_t* data, size_t size);
size_t vertex_size(uint8_t vtxfmt);
// Parses `size` bytes of display list commands (host byte order).
void run_display_list(const uint8_t* data, uint32_t size);

// Texture cache (gx_texture.cpp)
void texture_new_frame();
void resolve_textures(DrawCall& dc, uint32_t used_maps);
// An EFB copy kept at `dest`: its texture `id`, native size w x h, format and bytes in memory; `src` its source
// rectangle (native EFB pixels) and `aspect` the display aspect of the picture it was copied from (copy_aspect() at
// GXCopyTex), which copy_to_memory needs; `mips`: the copy's texture has renderer-made detail levels (a mipmap copy of
// the shadow pass, gx_state.cpp)
void register_efb_copy(const void* dest, TexId id, int w, int h, uint32_t fmt, uint32_t bytes, const Rect& src,
                       float aspect, bool mips = false);
TexId efb_copy_at(const void* dest);  // the texture of the last EFB copy kept at `dest`, 0: none
// gx.h GXPortCopyToMemory (0.6.0; docs/RENDERER.md "Copies read by the CPU"): the last EFB copy kept at `dest` read
// back from the GPU, reduced to its native size (of a picture wider than 16:9 only the middle part, the console's 16:9
// view), written at `dest` in its GX format and tiles (at most `size` bytes) and then forgotten. False, nothing
// written: no copy kept at `dest` (or the game wrote that memory after the copy: the copy is dropped), or the read-back
// failed (the copy is kept).
bool copy_to_memory(void* dest, uint32_t size);
// FZGX_CAPTURE_DUMP (development): writes the PNG of the last copy_to_memory, if that kept one. Called by
// GXPortCopyToMemory after its "readback" stage, so --perf counts the read-back without the PNG writing.
void write_copy_readback_dump();
void destroy_all_textures();
void texture_resources(Resources& r);  // cache and EFB copy entries (render.h resources())

// Default state (gx_init.cpp)
void set_default_state(const GXRenderModeObj* rmode);

// Uniform helpers
void update_texsize(int map);
void update_fog_range_disabled();

// ---- The shadow pass (0.4.0; gx_state.cpp, docs/RENDERER.md "Shadow pass") --------------------------------------
// gx.h GXPortPassBegin asks for it at the higher shadow qualities (render.h shadow_quality); it starts at the first
// draw or texture copy after that call, when the rectangle it draws in is known (the scissor box of that draw, or the
// scissor box and the source rectangle of that copy), and ends at GXPortPassEnd. While it is on, the backend sends
// the draws, clears and texture copies to a target of its own (Backend::begin_pass / end_pass).
struct ShadowPass {
  bool pending = false;  // asked for (GXPortPassBegin), not started yet
  bool on = false;       // started: the backend draws into the pass's target
  uint32_t kind = 0;     // GX_PORT_PASS_*
  int mult = 1;          // the target's pixels per EFB pixel, in both directions
  Rect rect;             // native EFB pixels (the operation that started it)
};
extern ShadowPass g_pass;
void pass_start(const Rect& first);  // the pending pass starts for an operation in `first` (native EFB pixels)
// Frame interpolation (interp.cpp present_interpolated): a replay while the game's pass draws puts it aside (the
// backend's pass ends, its target keeps what the game drew) and takes it up again afterwards. pass_suspend: true when
// a pass was put aside (pass_resume then starts it again).
bool pass_suspend();
void pass_resume();

}  // namespace fzgx::render::gx
