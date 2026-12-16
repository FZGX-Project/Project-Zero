// Interface between the GX front end (src/render/gx) and a graphics API backend. The front end
// turns GX calls into draws with ready-made vertex data and uniform blocks, textures decoded to
// RGBA8 and EFB copy / clear / peek requests; the backend owns the GPU objects: the EFB render
// target (internal resolution = native size times scale), textures, display images and the window.
// Vulkan is implemented in src/render/vulkan; an OpenGL 4.1 core backend can implement the same
// interface later.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

#include "gx/uniforms.h"
#include "render.h"

struct SDL_Window;

namespace fzgx::render {

using TexId = uint32_t;  // 0 = none
using BufId = uint32_t;  // static buffers (Backend::create_static_buffer); 0 = none

enum class Topology : uint8_t { Triangles, Lines, Points };

// SamplerDesc::max_lod: no limit (VK_LOD_CLAMP_NONE); the texture's last level is the limit.
constexpr float kLodNoClamp = 1000.0f;

struct SamplerDesc {
  uint8_t wrap_s = 0, wrap_t = 0;  // GXTexWrapMode
  uint8_t min_filter = 1;          // GXTexFilter
  uint8_t mag_filter = 1;          // GX_NEAR / GX_LINEAR
  // anisotropic filtering as log2 of the count: 0 = none, 1 = 2x, 2 = 4x (the game's GXAnisotropy values GX_ANISO_1,
  // _2, _4 are these), 3 = 8x, 4 = 16x (render.h texture options); the backend limits it to what the GPU offers
  uint8_t max_aniso = 0;
  // the texture options' forced anisotropy also on textures without detail levels (3D draws); false: only with mipmaps
  // (the game's own GXAnisotropy, as before)
  bool aniso_any_level = false;
  float min_lod = 0, max_lod = 0, lod_bias = 0;
  bool operator==(const SamplerDesc&) const = default;
};

// Fixed-function state of a draw (becomes pipeline state / dynamic state).
struct RasterState {
  Topology topology = Topology::Triangles;
  uint8_t cull = 0;          // GXCullMode (triangles only)
  uint8_t blend_type = 0;    // GXBlendMode
  uint8_t blend_src = 1, blend_dst = 0, logic_op = 3;
  bool color_update = true, alpha_update = true;
  bool dst_alpha = false;    // constant destination alpha (alpha channel written without blending)
  bool efb_alpha = false;    // the EFB pixel format has an alpha channel
  bool z_enable = true, z_update = true;
  uint8_t z_func = 3;        // GXCompare
  bool alpha_test = false;   // shader variant with discard
  bool z_texture = false;    // shader variant writing depth
  bool operator==(const RasterState&) const = default;
};

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;  // native EFB pixels
};

// The EFB's internal resolution (docs/WIDESCREEN.md "Renderer"): `scale_y` EFB pixels per native pixel vertically
// (Config::internal_scale) and `efb_scale_x(scale_y, wide_aspect)` horizontally. Pictures up to 16:9 (the game's own
// 4:3 and anamorphic 16:9) use square scales, as the console; a wider picture (the ultrawide option, render.h
// set_wide_aspect) is the same 640-pixel-wide frame shown wider, so the EFB gets more columns per native pixel: at
// least one per column of the widest picture at that height (aspect / (4/3) times scale_y, rounded up to an integer so
// that every EFB rectangle stays integer). Every backend uses this rule.
constexpr int kMaxScaleX = 24;
inline int efb_scale_x(int scale_y, float wide_aspect) {
  if (!(wide_aspect > 16.0f / 9.0f + 1e-4f)) return scale_y;
  const int sx = (int)std::ceil((double)scale_y * wide_aspect * 0.75 - 1e-3);
  return std::clamp(sx, scale_y, std::min(kMaxScaleX, 4 * scale_y));
}

struct DrawCall {
  RasterState rs;
  const GpuVertex* vertices = nullptr;
  uint32_t vertex_count = 0;
  const uint32_t* indices = nullptr;  // triangle list / line list / point list indices
  uint32_t index_count = 0;
  const VertexUniforms* vu = nullptr;
  uint64_t vu_version = 0;            // changes whenever *vu changed since the last draw
  const PixelUniforms* pu = nullptr;
  uint64_t pu_version = 0;
  TexId tex[8] = {};
  SamplerDesc samp[8];
  float viewport[6] = {};             // left, top, width, height (native EFB pixels, may be fractional), near, far (0..1)
  Rect scissor;                       // native EFB pixels, already clipped and offset
  // Optional (frame interpolation's replays): the same vertices and indices are already in static buffer `buf`
  // (Backend::create_static_buffer), the vertices from element `buf_first_vertex` on, the indices from element
  // `buf_first_index` on; a backend with static buffers draws from there instead of copying `vertices` / `indices`
  // (which stay valid for one without).
  BufId buf = 0;
  uint32_t buf_first_vertex = 0, buf_first_index = 0;
};

struct EfbCopy {
  Rect src;                 // native EFB pixels
  uint32_t format = 0x6;    // GXTexFmt / copy format (display copies: RGBA8 semantics)
  bool half = false;        // GXSetTexCopyDst mipmap: 2x2 box filter
  bool depth = false;       // source is the depth buffer (Z formats)
  bool intensity = false;   // RGB -> Y conversion (GX_TF_I4/I8/IA4/IA8)
  bool efb_alpha = true;    // EFB has an alpha channel (else alpha reads 255)
  uint8_t gamma = 0;        // GXGamma (display copies)
  float yscale = 1.0f;      // display copies: vertical scale
  bool vfilter_on = false;  // apply the 7-tap vertical copy filter
  uint8_t vfilter[7] = {0, 0, 21, 22, 21, 0, 0};
  uint8_t clamp = 3;        // GXFBClamp bits: filter does not read above the top / below the bottom of the source
  float aspect = 0.0f;      // display copies: the aspect the picture is shown at (render.h set_display_aspect when the
                            // copy was made; 0 = the backend's set_display_aspect value at present)
  // console colours (render.h set_console_colour; docs/RENDERER.md "Console colours"): the copy's colour channels
  // reduced to 6 bits as the console's RGBA6 EFB holds them (its alpha too when the EFB has alpha), with the
  // console's 2x2 ordered dithering per native pixel when `dither` (GXSetDither); both false unless the option is on
  // and the EFB has the RGBA6 format. The copy shader's flags bits 5 and 6.
  bool six_bit = false;
  bool dither = false;
};

class Backend {
 public:
  virtual ~Backend() = default;
  virtual bool init(SDL_Window* window, const Config& config) = 0;
  virtual void shutdown() = 0;
  // EFB pixels per native pixel, horizontally and vertically (efb_scale_x; equal unless a picture wider than 16:9 is
  // served). Every native GX coordinate (viewport, scissor, clears, copy rectangles and the sizes of their textures,
  // peeks) is scaled per axis.
  virtual int scale_x() const = 0;
  virtual int scale_y() const = 0;

  // Textures: RGBA8, `levels` mip levels. Every level is uploaded exactly once, right after
  // creation (changed contents get a new texture), so uploads may run before the frame's draws.
  virtual TexId create_texture(int width, int height, int levels) = 0;
  virtual void upload_texture(TexId id, int level, int width, int height, const uint8_t* rgba) = 0;
  virtual void destroy_texture(TexId id) = 0;

  virtual void draw(const DrawCall& dc) = 0;

  // EFB operations. Clears respect the given channel enables.
  virtual void clear_efb(const Rect& r, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24) = 0;
  // Copies an EFB rectangle into a texture (format conversion done on the GPU) and returns it. `reuse` (0: none) is
  // the texture of an earlier copy to the same destination, which this copy replaces: when it has the size of the new
  // copy it is overwritten and returned (draws recorded before still read the old picture), so that a copy the game
  // repeats every frame does not create and destroy a GPU image each time; otherwise a new texture is returned.
  virtual TexId copy_to_texture(const EfbCopy& c, int& out_w, int& out_h, TexId reuse) = 0;
  // Copies an EFB rectangle into the display image identified by `xfb` (a pointer used as a key).
  virtual void copy_to_display(const EfbCopy& c, const void* xfb) = 0;
  // EFB readback of one native pixel: colour as RGBA8, depth as 24-bit value.
  virtual bool peek_color(int x, int y, uint8_t rgba[4]) = 0;
  virtual bool peek_depth(int x, int y, uint32_t& z24) = 0;
  virtual bool read_efb_rgba(std::vector<uint8_t>& rgba, int& w, int& h) = 0;
  // An EFB copy's texture (copy_to_texture) read back from the GPU (0.6.0, gx.h GXPortCopyToMemory; docs/RENDERER.md
  // "Copies read by the CPU"). texture_size: the size of its first level (the copy's internal resolution; false: no
  // such texture). read_texture_rgba: the rectangle `part` of its first level (texture pixels, inside the texture) as
  // RGBA8, part.w x part.h pixels, rows top-down; waits for the GPU to finish what was recorded so far (one round
  // trip). False: no such texture, a part outside it, the device or context was lost, or not supported (then `rgba`
  // holds nothing usable).
  virtual bool texture_size(TexId /*id*/, int& /*w*/, int& /*h*/) { return false; }
  virtual bool read_texture_rgba(TexId /*id*/, const Rect& /*part*/, std::vector<uint8_t>& /*rgba*/) { return false; }

  // Shows the most recent display copy (or black) in the window, or keeps it as the last frame when
  // headless; ends the GPU frame.
  virtual void present(bool black) = 0;
  virtual bool read_last_frame_rgba(std::vector<uint8_t>& rgba, int& w, int& h) = 0;
  virtual void on_window_resized() = 0;
  virtual void set_vsync(bool on) = 0;
  // Aspect (width / height, > 0) a display copy without its own EfbCopy::aspect is shown at in the window.
  virtual void set_display_aspect(float aspect) = 0;
  // The aspect of the picture the last present() showed (or of the last display copy before any present): its
  // display copy's EfbCopy::aspect, else the set_display_aspect value.
  virtual float shown_aspect() const = 0;
  // Called when the internal resolution changes (scales >= 1, already chosen by render.cpp: efb_scale_x): recreates the
  // EFB (contents lost).
  virtual bool set_scale(int scale_x, int scale_y) = 0;
  // Development (render.h resources()): adds the backend's object counts and device memory.
  virtual void add_resources(Resources& r) = 0;
  // Diagnostics (render.h device_info(), request_thumbnail(), take_thumbnail()).
  virtual DeviceInfo device_info() const { return {}; }
  virtual void request_thumbnail(int, int) {}
  virtual bool take_thumbnail(std::vector<uint8_t>&, int&, int&) { return false; }
  virtual void set_indicator(uint32_t) {}
  // Presentation options (render.h set_presentation): taken at the next present to the window. The defaults
  // (Bilinear, sharpening 0, brightness 0) present exactly as before 0.4.0.
  virtual void set_presentation(const Presentation& /*p*/) {}
  // render.h read_window_rgba: the window's picture composed into an image of ww x wh (false: not supported).
  virtual bool read_window_rgba(int /*ww*/, int /*wh*/, std::vector<uint8_t>& /*rgba*/, int& /*w*/, int& /*h*/) {
    return false;
  }
  // Texture options (render.h set_texture_options): the GX front end calls drop_samplers once from the game thread
  // after their generation changed, before the next draw; the backend forgets every sampler it made (freeing them once
  // the GPU has finished the draws that use them), so that the new descs make new ones and the cache stays small.
  virtual void drop_samplers() {}
  // The most anisotropic filtering the GPU offers (1: none).
  virtual int max_anisotropy() const { return 1; }
  // The shadow pass (render.h set_shadow_quality, gx.h GXPortPassBegin / GXPortPassEnd): from begin_pass until
  // end_pass the draws, clears and texture copies go to a separate single-sample target `mult` times the internal
  // resolution of the native rectangle `native` (the main EFB keeps its contents). Called only with mult > 1; false:
  // not supported (the pass draws into the EFB as at mult 1), or not yet: take_pass_redraw.
  virtual bool begin_pass(int /*mult*/, const Rect& /*native*/) { return false; }
  virtual void end_pass() {}
  // render.h take_shadow_redraw: true once after begin_pass declined a pass only for a while (Vulkan in a player's
  // window: its single-sample pipelines were still being made by the worker thread) and the pass can run now; the
  // shadows drawn at normal quality meanwhile are to be drawn again. Game thread.
  virtual bool take_pass_redraw() { return false; }
  // Anti-aliasing (render.h set_edge_smoothing / set_post_smoothing; docs/RENDERER.md "Anti-aliasing"). set_samples:
  // the samples per EFB pixel (1, 2, 4, 8; the backend takes the most its GPU offers up to it) and sample shading that
  // the EFB gets at the next set_scale, which render.cpp calls right after it (between frames or right after a display
  // copy) and which then makes the EFB again also at the same scale (contents lost; one remake for a change of both);
  // true when they differ from what the EFB has. samples() / sample_shading(): what the EFB has (1 / false: off).
  // set_post_aa: from the next display copy on.
  virtual bool set_samples(int /*samples*/, bool /*sample_shading*/) { return false; }
  virtual int samples() const { return 1; }
  virtual bool sample_shading() const { return false; }
  virtual void set_post_aa(PostAA /*mode*/) {}
  // The EFB will soon get these samples (render.h set_edge_smoothing; the EFB itself may be made again only after the
  // next display copy): what the backend can prepare for them, it starts now (Vulkan: the worker thread makes the
  // sample mode's pipelines). Game thread.
  virtual void prepare_samples(int /*samples*/, bool /*sample_shading*/) {}
  // render.h pipelines_pending / wait_pipelines_ready: work a change of the anti-aliasing started on another thread
  // and not finished yet (Vulkan: the pipelines of the sample mode asked for, the shadow pass's single-sample ones, the
  // post-process smoothing's pipelines and textures); wait: at most `ms` milliseconds, true when nothing is left. Game
  // thread.
  virtual bool pipelines_pending() { return false; }
  virtual bool wait_pipelines_ready(int /*ms*/) { return true; }
  // Post-process smoothing modes that cannot run on this GPU: their pipelines (OpenGL: programs) or SMAA's textures
  // could not be made. The backend marks them (and reports it once); the display copies then stay unsmoothed with
  // that mode, while the other mode may still work. render.h post_smoothing_in_use. Any thread.
  bool post_aa_failed(PostAA mode) const {
    return mode != PostAA::Off && ((post_aa_failed_.load(std::memory_order_relaxed) >> (int)mode) & 1u) != 0;
  }
  void mark_post_aa_failed(PostAA mode) {
    if (mode != PostAA::Off) post_aa_failed_.fetch_or((uint8_t)(1u << (int)mode), std::memory_order_relaxed);
  }
  // UI overlay (render.h overlay_init ...): the backend's Dear ImGui renderer. set_overlay's draw data is drawn over
  // the picture by the next present to the window, then dropped.
  virtual bool overlay_init() { return false; }
  virtual void overlay_shutdown() {}
  virtual void overlay_new_frame() {}
  virtual void set_overlay(ImDrawData*) {}
  virtual bool render_overlay_rgba(ImDrawData*, std::vector<uint8_t>&, int&, int&) { return false; }
  // render.h present_paused: the picture of the last present() again, with the overlay (the in-game menu).
  virtual void present_paused() {}
  // Frame interpolation (docs/FRAMERATE.md): while on, draws, clears and copies go to a second EFB of the same size
  // (the game's EFB keeps its contents), and present() shows the display copies made meanwhile; off restores the
  // game's EFB and the display image the next present() shows. False: not supported (no interpolated pictures).
  virtual bool set_replay_target(bool /*on*/) { return false; }
  // Frame pacing (render.h commit / present_ready): commit() is present() without showing anything in the window (the
  // GPU frame ends, the picture becomes the one readbacks and thumbnails see); present_ready() is false while a present
  // to the window would wait for the display (vertical sync, every image queued) and must not block. An OpenGL backend:
  // commit = present without the buffer swap; present_ready = true (swap interval 0 or 1, the pacer limits the rate).
  virtual void commit(bool black) { present(black); }
  virtual bool present_ready() { return true; }
  // Static buffers (frame interpolation: a recorded picture's vertices and indices, written once and drawn by several
  // replays; DrawCall::buf): `bytes` of memory the CPU writes through map_static_buffer (until the first draw from it)
  // and draws read; destroy_static_buffer frees it once the GPU has finished the draws submitted before. 0 / nullptr:
  // not supported (the draws copy their data as usual).
  virtual BufId create_static_buffer(size_t /*bytes*/) { return 0; }
  virtual void* map_static_buffer(BufId) { return nullptr; }
  // The CPU has written the buffer (no more writes): the backend may move it to memory the GPU reads faster.
  virtual void finish_static_buffer(BufId) {}
  virtual void destroy_static_buffer(BufId) {}
  // The frame interpolation was switched off (render.h set_interpolation(false); never during a replay): the second EFB
  // of set_replay_target can be given back (the next replay makes it again). A backend also gives it back when the EFB
  // changes size or edge smoothing (set_scale), so that it does not stay for the rest of the session.
  virtual void drop_replay_target() {}

 private:
  std::atomic<uint8_t> post_aa_failed_{0};  // post_aa_failed: bit 1 << PostAA
};

Backend* create_vulkan_backend();
// The OpenGL 4.1 core backend (src/render/gl); nullptr when this build has none (no OpenGL headers).
Backend* create_opengl_backend();
// The OpenGL backend's part of render.h pipelines_pending / wait_pipelines_ready (gl/gl_postaa.cpp): the post-process
// smoothing asked for still needs its programs (or SMAA its textures); gl_prepare_post_aa makes them now on the calling
// thread's GL context (programs cannot be made on a worker thread as Vulkan's pipelines are) instead of at the next
// display copy, and is true when nothing is left. `b` must be the OpenGL backend.
bool gl_post_aa_pending(Backend& b);
bool gl_prepare_post_aa(Backend& b);

// Development timing counters (render.h timing()); backends add their GPU times here.
Timing& timing_mut();

}  // namespace fzgx::render
