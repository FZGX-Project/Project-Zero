// OpenGL 4.1 core backend (docs/RENDERER.md "OpenGL backend"): the same Backend as the Vulkan one (src/render/vulkan),
// written against OpenGL. The EFB is a framebuffer object (RGBA8 colour + 32-bit float depth textures) at `scale_x` x
// `scale_y` times the native 640x528, stored with its top row first exactly like the Vulkan EFB image (the vertex
// shader flips y as for Vulkan), so EFB copies, peeks and readbacks read the same rows as there; only the present to
// the window (whose row 0 is at the bottom) flips. Draws use one uber program per shader variant (z texture, wide
// lines) with the std140 blocks of gx/uniforms.h unchanged; vertices, indices and uniform blocks stream through ring
// buffers. The UI overlay (Dear ImGui's draw data, drawn by a small renderer of this backend) is in gl_overlay.cpp, the
// frame interpolation's second EFB and static buffers in gl_interp.cpp.
//
// Contexts and threads: a GL context is current on one thread at a time and cannot be taken from a thread that blocks
// (WGL / EGL / CGL refuse while it is current elsewhere). The game's renderer calls come from the thread that runs game
// code (docs/ARCHITECTURE.md "Baton"): nearly always the main thread, which owns the main context; the VI's retrace
// (present, frame dumps) can run on a game thread (the background JPEG decoder of bg_common.c) while the main thread
// waits. Such calls make a second context, created with the main one and sharing its objects, current for the call and
// release it afterwards (Scope below); FBOs and VAOs are not shared between contexts, so each context has its own.
// Ordering between the two: the main context fences + flushes after every display copy and present, the second waits
// for that fence; the second fences + flushes when it is released, the main one waits for that at its next call.
// With a window a third context belongs to the presenter thread (gl_present.cpp), which only blits the composed
// pictures into the window and swaps its buffers (the swap may wait for the display with vertical sync).
// Linux: EGL (Wayland, SDL's other EGL video drivers) binds a window's surface to one thread at a time, and the main
// thread keeps the window's, so the second context is made current with a hidden window of its own (create_contexts).
// For the same reason the main context gives the game's window to the presenter thread while that runs and is current
// with a hidden window of its own meanwhile (presenter_start); the game's thread then never draws into the window.
#pragma once

#include <SDL3/SDL_video.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../backend.h"
#include "../efb_resolve.h"
#include "gl_loader.h"

struct ImDrawData;
struct ImTextureData;

namespace fzgx::render::gl {

struct Tex {
  GLuint id = 0;
  int w = 0, h = 0, levels = 1;
  bool copy_target = false;  // made by copy_to_texture
  float shown_at = 0.0f;     // display images: the aspect they are shown at (EfbCopy::aspect; 0 = display_aspect_)
  uint64_t bytes = 0;        // video memory (resources())
  uint64_t serial = 0;       // unique per texture made (make_tex): framebuffer attachments recognise it by this (GL
                             // reuses the names of deleted textures)
  uint64_t batch_mark = 0;   // == GlBackend::batch_serial_: a draw of the pending batch samples it (flush_batch)
};

// Edge smoothing (gl_msaa.cpp): the multisampled renderbuffers draws and clears render into instead of the EFB's
// textures, which receive their resolve (samples 0: none).
struct MsBuffers {
  GLuint color = 0, depth = 0;
  int samples = 0;
  uint64_t bytes = 0;  // video memory (resources())
};

// A static buffer (backend.h create_static_buffer: a recorded picture's vertices and indices for the frame
// interpolation's replays): a GL buffer with GL_STATIC_DRAW, mapped while the CPU writes it (map_static_buffer) and
// unmapped by finish_static_buffer, when the driver moves it to video memory; draws read it only after that.
struct StaticBuf {
  GLuint buf = 0;
  size_t bytes = 0;
  void* map = nullptr;  // while the CPU writes it
  bool ready = false;   // finished: draws read it
};

// A streaming ring buffer (vertices + indices, uniform blocks), each quarter fenced: a quarter is written again only
// after the GPU finished the draws that read it the lap before. With ARB_buffer_storage the ring stays mapped and the
// CPU writes it directly; the plain 4.1 path gathers what a batch of draws writes in CPU memory and writes it into the
// ring with one glBufferSubData before it issues the batch's draws (gl_draw.cpp ring_alloc, ring_write, flush_batch).
struct Ring {
  GLuint buf = 0;
  size_t size = 0, head = 0;
  uint8_t* map = nullptr;  // persistent mapping, or null
  static constexpr int kSegs = 4;
  GLsync fence[kSegs] = {};
  int seg = 0;
  uint32_t pending = 0;  // quarters left behind, fenced at the next allocation (batches: at the next flush_batch)
  // changes whenever the allocations move on to another quarter: data written before must not be referenced by later
  // draws (the quarter's fence would not cover them), so the uniform blocks are written again
  uint64_t epoch = 1;
  // the plain 4.1 path's batch (flush_batch): what its draws wrote, the ring's bytes from stage_off on (stage_len of
  // them; 0: nothing), kept in CPU memory until the batch is issued
  std::vector<uint8_t> stage;
  size_t stage_off = 0, stage_len = 0;
};

// GL state of one context as last set by the backend (to skip redundant calls); reset_state() sets every part of it
// (after code that changes GL state behind the cache, such as ImGui's own renderer, FZGX_GL_IMGUI_DRAW=1).
struct State {
  GLuint program = 0, draw_fbo = 0, read_fbo = 0, vao = 0;
  float vp[4] = {};
  float depth[2] = {};
  int sc[4] = {};
  bool scissor = false, cull = false, depth_test = false, depth_write = false, blend = false, logic = false;
  bool multisample = false, sample_shading = false;  // GL_MULTISAMPLE, GL_SAMPLE_SHADING (edge smoothing)
  GLenum cull_face = 0, depth_func = 0, logic_op = 0;
  GLenum blend_f[4] = {};   // src colour, dst colour, src alpha, dst alpha
  GLenum blend_eq[2] = {};  // colour, alpha (no blend constant: no GL blend uses it)
  uint8_t color_mask = 0xFF;
  int unit = -1;  // active texture unit
  GLuint tex[8] = {}, smp[8] = {};
  GLuint ubo[2] = {};
  size_t ubo_off[2] = {};
};

// Objects of one GL context (FBOs and VAOs are per context) and its state.
struct Ctx {
  SDL_GLContext ctx = nullptr;
  bool ready = false;           // the objects below exist
  GLuint vao = 0;               // the vertex ring's attributes
  GLuint vao_empty = 0;         // full-target triangles (gl_VertexID)
  GLuint vao_static = 0;        // draws from a static buffer (frame interpolation's replays)
  GLuint vao_static_buf = 0;    // the buffer vao_static's attributes point at (0: none)
  GLuint fbo_efb[2] = {};       // the EFB and the frame interpolation's second one (GlBackend::efb_fbo)
  uint64_t efb_serial[2] = {};  // Tex::serial of the colour texture attached to each (0: none)
  GLuint fbo_draw = 0;          // copies: the destination texture
  GLuint fbo_read = 0;          // blits and readbacks: the source texture
  GLuint fbo_resolve = 0;       // edge smoothing: the EFB's textures, the resolve's destination (gl_msaa.cpp)
  uint64_t resolve_serial = 0;  // Tex::serial of the colour texture attached to it (0: none)
  // framebuffer objects of this context that still hold the images of an EFB that was destroyed (bits 0, 1: fbo_efb[i],
  // 2: fbo_resolve): released when this context is current (GlBackend::release_attachments)
  uint8_t detach = 0;
  int swap_interval = -1;
  State st;
  // the UI overlay's (gl_overlay.cpp): its vertex array with the ImDrawVert attributes, the vertex and index buffers it
  // reads (orphaned at every draw) and their sizes; made at the overlay's first draw on this context
  GLuint ui_vao = 0, ui_vbo = 0, ui_ibo = 0;
  size_t ui_vbo_size = 0, ui_ibo_size = 0;
};

struct SamplerHash {
  size_t operator()(const SamplerDesc& s) const {
    uint32_t f[3];
    std::memcpy(&f[0], &s.min_lod, 4);
    std::memcpy(&f[1], &s.max_lod, 4);
    std::memcpy(&f[2], &s.lod_bias, 4);
    uint64_t h =
        s.wrap_s | (s.wrap_t << 4) | (s.min_filter << 8) | (s.mag_filter << 12) | ((uint64_t)s.max_aniso << 16) |
        ((uint64_t)s.aniso_any_level << 20);
    for (uint32_t v : f) h = (h ^ v) * 0x100000001B3ull;
    return (size_t)h;
  }
};

// One linked draw program (gl_draw.cpp gx_program) and its plain uniforms' last values.
struct Prog {
  GLuint id = 0;
  GLint loc_ysign = -1, loc_line = -1;
  float ysign = 1.0f;
  float line[4] = {};
};

// A draw prepared by GlBackend::draw (its vertices, indices and uniform blocks written, its state worked out) for
// issue_draw, which makes its GL calls. With persistent rings each draw is issued at once; the plain 4.1 path keeps the
// draws of a batch (batch_) and issues them after one write of what they wrote into each ring (flush_batch): one
// buffer write per ring and batch instead of two maps per draw.
struct DrawCmd {
  Prog* prog = nullptr;
  GLuint static_buf = 0;  // the vertices and indices are in this static buffer (0: in the vertex ring)
  GLenum mode = 0;
  GLsizei count = 0;  // indices
  size_t io = 0;      // offset of the indices
  GLint base_vertex = 0;
  size_t vu_off = 0, pu_off = 0;  // the uniform blocks in the uniform ring
  float vp[4] = {}, depth[2] = {};
  int sc[4] = {};
  float ysign = 1.0f;
  bool wide_line = false;
  float line[4] = {};
  bool cull = false, z_test = false, z_write = false, blend = false, logic = false;
  GLenum cull_face = 0, z_func = 0, logic_op = 0;
  uint8_t color_mask = 15;
  GLenum blend_f[4] = {}, blend_eq[2] = {};
  GLuint tex[8] = {}, smp[8] = {};
};

class GlBackend final : public Backend {
 public:
  bool init(SDL_Window* window, const Config& config) override;
  void shutdown() override;
  int scale_x() const override { return scale_x_; }
  int scale_y() const override { return scale_y_; }

  TexId create_texture(int width, int height, int levels) override;
  void upload_texture(TexId id, int level, int width, int height, const uint8_t* rgba) override;
  void destroy_texture(TexId id) override;

  void draw(const DrawCall& dc) override;

  void clear_efb(const Rect& r, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24) override;
  TexId copy_to_texture(const EfbCopy& c, int& out_w, int& out_h, TexId reuse) override;
  void copy_to_display(const EfbCopy& c, const void* xfb) override;
  bool peek_color(int x, int y, uint8_t rgba[4]) override;
  bool peek_depth(int x, int y, uint32_t& z24) override;
  bool read_efb_rgba(std::vector<uint8_t>& rgba, int& w, int& h) override;
  bool texture_size(TexId id, int& w, int& h) override;                                // gl_device.cpp
  bool read_texture_rgba(TexId id, const Rect& part, std::vector<uint8_t>& rgba) override;  // gl_device.cpp

  void present(bool black) override;
  bool read_last_frame_rgba(std::vector<uint8_t>& rgba, int& w, int& h) override;
  void on_window_resized() override {}  // the window's framebuffer follows the window
  void set_vsync(bool on) override { cfg_.vsync = on; }
  void set_display_aspect(float aspect) override { display_aspect_ = aspect; }
  float shown_aspect() const override;
  bool set_scale(int scale_x, int scale_y) override;
  // edge smoothing (gl_msaa.cpp): the samples set_scale gives the next EFB, and what the EFB has
  bool set_samples(int samples, bool sample_shading) override;
  int samples() const override { return samples_; }
  bool sample_shading() const override { return sample_shading_; }
  void add_resources(Resources& r) override;
  DeviceInfo device_info() const override { return info_; }
  void request_thumbnail(int w, int h) override {
    thumb_req_w_ = w;
    thumb_req_h_ = h;
  }
  bool take_thumbnail(std::vector<uint8_t>& rgba, int& w, int& h) override;
  void set_indicator(uint32_t rgb) override { indicator_.store(rgb); }
  void set_presentation(const Presentation& p) override {
    cfg_.stretch = p.stretch;
    // (area: smooth until the window passes are there, gl_present.cpp)
    cfg_.linear_scaling = p.filter != ScaleFilter::Nearest;
    presentation_ = p;
  }
  int max_anisotropy() const override { return max_aniso_ > 1.0f ? (int)max_aniso_ : 1; }
  void commit(bool black) override;
  bool present_ready() override;  // gl_present.cpp: false while a picture waits for the presenter thread
  // UI overlay (gl_overlay.cpp): Dear ImGui's draw data drawn by this backend (ImGui's GLSL 410 program, no GL state
  // reads); imgui_impl_opengl3 registers the renderer with ImGui
  bool overlay_init() override;
  void overlay_shutdown() override;
  void overlay_new_frame() override;
  void set_overlay(ImDrawData* draw_data) override { overlay_ = draw_data; }
  bool render_overlay_rgba(ImDrawData* draw_data, std::vector<uint8_t>& rgba, int& w, int& h) override;
  void present_paused() override;
  // frame interpolation (gl_interp.cpp, docs/FRAMERATE.md): the second EFB, static buffers
  bool set_replay_target(bool on) override;
  void drop_replay_target() override;  // the second EFB is given back (also by set_scale)
  BufId create_static_buffer(size_t bytes) override;
  void* map_static_buffer(BufId id) override;
  void finish_static_buffer(BufId id) override;
  void destroy_static_buffer(BufId id) override;

  // Makes a context of this backend current on the calling thread for the duration of a backend call (see the top of
  // this file). ok() false: no context could be made current (the call does nothing).
  class Scope {
   public:
    explicit Scope(GlBackend* b);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    bool ok() const { return ok_; }

   private:
    GlBackend* b_;
    bool ok_ = true, foreign_ = false;
  };

  // The window that the second context is made current with (Scope): on Linux its own hidden one, where it could be
  // made (the top of this file), else the game's window (or own_window_), as on Windows.
  SDL_Window* second_context_window() const {
#if defined(__linux__)
    if (other_window_) return other_window_;
#endif
    return win_;
  }

  // ---- gl_device.cpp
  static bool fail_at(const char* stage);  // development: FZGX_GL_FAIL_AT (init's failure paths)
  bool create_contexts();
  bool detect_features();
  void make_ctx_objects(Ctx& c);
  void destroy_ctx_objects(Ctx& c);
  bool create_efb();
  void destroy_efb();
  GLuint efb_fbo(Ctx& c);             // the context's framebuffer object with the current EFB attached
  // the colour texture of an EFB goes away (free_tex, before it is deleted): the framebuffer objects of both contexts
  // that hold its images (fbo_efb slots, fbo_resolve) let them go - at once on the current context, the other one at
  // its next call (release_attachments)
  void forget_efb(const Tex& color);
  void release_attachments(Ctx& c);  // c must be current
  void fence_home();
  bool check_lost();  // the context was lost (GPU reset): reported once, every later call does nothing
  // ---- gl_present.cpp: presents to the window, the presenter thread
  void present_to_window(const Tex* img);
  void presenter_start();
  void presenter_stop();
  void presenter_main();
  void presenter_free_images();
  void presenter_submit();  // the picture of the last present_to_window to the presenter (end of present)
  void end_of_frame();
  void check_errors(const char* where);
  void record_thumbnail(const Tex& src);
  void collect_thumbnail();
  bool snapshot_efb();
  void release_peek_buffer();
  size_t peek_index(int x, int y) const;
  bool read_texture(const Tex& t, std::vector<uint8_t>& out, const Rect* part = nullptr);  // part: texture pixels
  void gpu_time_begin();
  void gpu_time_end();

  // ---- gl_postaa.cpp: post-process smoothing of every display copy (FXAA, SMAA; docs/RENDERER.md "Post-process
  // smoothing (FXAA, SMAA)"). copy_to_display asks post_aa_source for the texture to copy into (null: the mode is off,
  // the copy goes into the display image as always), then post_aa_run draws the smoothed picture into it.
  void set_post_aa(PostAA mode) override { post_request_.store((uint8_t)mode, std::memory_order_relaxed); }
  Tex* post_aa_source(int w, int h);
  void post_aa_run(Tex& dst);
  bool post_aa_prepare(int w, int h);
  bool make_post_programs();
  bool make_smaa_textures();
  void post_pass(int prog, Tex& dst, const Tex* const src[3], bool clear);
  void destroy_post_aa();                 // shutdown (the main context current)
  std::atomic<uint8_t> post_request_{0};  // PostAA (set_post_aa: any thread), taken at the next display copy
  PostAA post_mode_ = PostAA::Off;        // of the display copy being made
  bool post_failed_ = false;              // its programs failed: both stay off (SMAA textures: mark_post_aa_failed)
  GLuint post_progs_[4] = {};             // FXAA, SMAA edges, weights, blending (shared by the contexts)
  GLint post_loc_metrics_[4] = {-1, -1, -1, -1};
  Tex post_src_, post_edges_, post_blend_, smaa_area_, smaa_search_;

  // ---- gl_draw.cpp
  bool create_programs();
  void destroy_programs();
  GLuint compile(GLenum stage, const char* source, const char* defines, const char* name);
  GLuint link(std::initializer_list<GLuint> shaders, const char* name);
#ifdef __APPLE__
  Prog* gx_program(bool ztex, bool wide_line, bool dual, bool alpha_test);
#else
  Prog* gx_program(bool ztex, bool wide_line, bool dual = false);
#endif
  GLuint sampler(const SamplerDesc& s);
  Tex make_tex(int w, int h, int levels, GLenum internal_format);
  void free_tex(Tex& t);
  bool ring_init(Ring& r, size_t size);
  void ring_free(Ring& r);
  size_t ring_alloc(Ring& r, size_t bytes, size_t align);
  // writes `a` at `off` and `b` right after it (persistent mapping, or the batch's staging on the plain path)
  void ring_write(Ring& r, size_t off, const void* a, size_t na, const void* b = nullptr, size_t nb = 0);
  void fence_pending(Ring& r);      // the quarters left behind are fenced (after the draws that read them were issued)
  void ring_upload_batch(Ring& r);  // the batch's staged bytes into the ring (flush_batch)
  // the plain 4.1 path: the batch's writes go into the rings, then its draws are issued (every operation that must
  // come after the draws recorded so far calls it first: clears, copies, peeks, readbacks, presents, texture changes)
  void flush_batch();
  void issue_draw(const DrawCmd& d);
  void run_copy(Tex& dst, const EfbCopy& c);
  // ---- gl_msaa.cpp: edge smoothing (docs/RENDERER.md "Edge smoothing"). With more than one sample the EFB's
  // framebuffer objects have multisampled renderbuffers (efb_ms_) in place of its textures, and the textures (what
  // copies, peeks and readbacks read) receive their resolve: resolve_efb before every read of a part not resolved since
  // the last change.
  bool create_efb_ms();             // the renderbuffers of an EFB of samples_ (create_efb)
  bool create_efb_or_off();  // create_efb, else (multisampled renderbuffers refused) create_efb without edge smoothing
  void free_ms(MsBuffers& m);
  // r in EFB pixels: colour = the samples' average; depth = the driver's choice of sample, only when the reader asks for
  // it (a copy of a Z format, peeks)
  void resolve_efb(const EfbRect& r, bool depth);
  void resolve_efb_all() { resolve_efb({0, 0, efb_color_.w, efb_color_.h}, true); }
  GLuint resolve_fbo(Ctx& c);       // the context's framebuffer object with the EFB's textures attached
  int supported_samples(int samples) const;  // the most the driver offers up to `samples` (1, 2, 4, 8)
  void upload_texture_level(const Tex& t, int level, int width, int height, const uint8_t* rgba);
  // state cache of the current context
  State& st() { return cur_->st; }
  void reset_state();              // sets every cached state of the current context to a known value
  void bind_for_edit(GLuint tex);  // texture unit 0 active with `tex` bound (uploads)
  void use_program(GLuint p);
  void bind_draw_fbo(GLuint f);
  void bind_read_fbo(GLuint f);
  void bind_vao(GLuint v);
  // the vertex attributes (GpuVertex) at offset 0 of the buffer bound to GL_ARRAY_BUFFER, into the bound VAO
  void point_attributes();
  void bind_static_vao(Ctx& c, GLuint buf);  // vao_static bound, its attributes and indices in `buf`
  void draw_overlay(ImDrawData* draw_data);  // gl_overlay.cpp: into the bound draw framebuffer
  // gl_overlay.cpp: the UI renderer's program, its objects of context `c`, its state for a framebuffer of fb_w x fb_h,
  // ImGui's texture requests (create, update, destroy), and the release of its objects
  bool ui_make_program();
  bool ui_ctx_objects(Ctx& c, size_t vtx_bytes, size_t idx_bytes);
  void ui_setup(const ImDrawData* draw_data, Ctx& c, int fb_w, int fb_h);
  void ui_update_texture(ImTextureData* tex);
  void ui_destroy_texture(ImTextureData* tex);
  void ui_free_objects();
  void set_cap(GLenum cap, bool on, bool& cached);
  void set_viewport(float x, float y, float w, float h);
  void set_depth_range(float n, float f);
  void set_scissor(bool on, int x, int y, int w, int h);
  void set_color_mask(uint8_t mask);
  void set_depth(bool test, bool write, GLenum func);
  void set_cull(bool on, GLenum face);
  void set_blend(bool on, const GLenum f[4], const GLenum eq[2]);
  void set_logic(bool on, GLenum op);
  void bind_texture(int unit, GLuint tex, GLuint smp);
  void bind_ubo(int index, GLuint buf, size_t off, size_t size);
  void no_raster_ops();  // copies, blits, clears of whole images: no blend / logic op / depth / cull / scissor

  // ---- state
  Config cfg_;
  bool headless_ = true;
  int scale_x_ = 1, scale_y_ = 1;       // EFB pixels per native pixel (backend.h efb_scale_x)
  float display_aspect_ = 4.0f / 3.0f;  // shape of the presented picture in the window (set_display_aspect)
  static constexpr int kEfbW = 640, kEfbH = 528;
  SDL_Window* win_ = nullptr;         // the game's window, or own_window_ (headless)
  SDL_Window* own_window_ = nullptr;  // headless: a hidden 1x1 window that only carries the context
#if defined(__linux__)
  SDL_Window* other_window_ = nullptr;  // the second context's hidden 1x1 window (second_context_window)
  SDL_Window* home_window_ = nullptr;   // the main context's hidden 1x1 window while the presenter runs (a window only)
#endif
  bool video_init_ = false;           // headless: this backend started SDL's video subsystem
  bool functions_ok_ = false;         // every required GL function was loaded (shutdown may call them)

  Ctx home_, other_;  // the main thread's context and the one for other threads
  std::thread::id home_thread_;
  Ctx* cur_ = nullptr;
  int scope_depth_ = 0;
  GLsync home_fence_ = nullptr;   // the main context's work up to the last display copy / present
  GLsync other_fence_ = nullptr;  // the other context's work up to its last release
  bool reported_thread_ = false;
  uint64_t other_calls_ = 0;  // calls served by other_ (FZGX_GL_VERBOSE prints the count at shutdown)

  // features (detect_features; FZGX_GL_PLAIN41=1 turns all optional ones off)
  int gl_major_ = 0, gl_minor_ = 0;
  bool plain41_ = false, clip_control_ = false, buffer_storage_ = false, debug_output_ = false;
  bool texture_storage_ = false;
  bool reset_status_ = false;  // glGetGraphicsResetStatus (4.5 / robustness): GPU resets are noticed at each present
  bool lost_ = false, reported_lost_ = false;  // the context was lost (check_lost)
  static constexpr int kHealthEvery = 60;      // presents between two health checks (end_of_frame)
  int health_count_ = 0;
  float max_aniso_ = 0.0f;  // 0: no anisotropic filtering
  GLint max_texture_size_ = 4096, ubo_align_ = 256;
  GLint max_samples_ = 1;  // GL_MAX_SAMPLES (edge smoothing)
  DeviceInfo info_;
  int errors_reported_ = 0;

  // EFB
  Tex efb_color_, efb_depth_, white_;
  uint64_t tex_serial_ = 0;              // the last Tex::serial given out
  uint64_t efb_gen_ = 1, peek_gen_ = 0;  // EFB changes (draws, clears) / the change the peek snapshot shows
  // frame interpolation (gl_interp.cpp): the second EFB while the game's is put aside, the game's display image
  Tex efb_alt_color_, efb_alt_depth_;
  // edge smoothing (gl_msaa.cpp): the samples of the EFB (1: off) and whether every sample is shaded; what set_samples
  // asked for (the next set_scale makes the EFB with it); the multisampled renderbuffers (of the game's EFB and of the
  // second one) and the part of the EFB resolved since its last change
  int samples_ = 1, samples_req_ = 1;
  bool sample_shading_ = false, shading_req_ = false;
  int asked_samples_ = 0;  // the last request given to set_samples (0: none yet), for its log line
  bool asked_shading_ = false;
  // development (FZGX_GL_EDGE_ALIASED_BLENDS=1): blended draws rasterised without multisampling, which makes the
  // pictures reproducible to the bit (gl_msaa.cpp "A few edge pixels vary"); their edges are then not smoothed
  bool aliased_blends_ = false;
  MsBuffers efb_ms_, efb_alt_ms_;
  ResolvedArea resolved_, resolved_depth_;  // colour, depth
  bool replay_ = false;
  const void* replay_saved_display_ = nullptr;
  std::vector<StaticBuf> statics_;  // BufId - 1
  std::vector<BufId> free_statics_;
  // UI overlay (gl_overlay.cpp)
  bool ui_ready_ = false;
  ImDrawData* overlay_ = nullptr;  // drawn by the next present_to_window
  GLuint ui_prog_ = 0;             // ImGui's GLSL 410 program (shared by the contexts)
  GLint ui_loc_proj_ = -1;         // its ProjMtx
  GLuint peek_pbo_ = 0;            // the snapshot of the EFB peeks read (snapshot_efb): colour RGBA8, then depth floats
  size_t peek_pbo_size_ = 0;
  const uint8_t* peek_map_ = nullptr;  // mapped for reading while the snapshot is current
  int peek_w_ = 0, peek_h_ = 0;

  // textures, display images
  std::vector<Tex> textures_;  // TexId - 1
  std::vector<TexId> free_ids_;
  std::unordered_map<const void*, Tex> displays_;
  std::vector<const void*> display_order_;
  const void* last_display_ = nullptr;
  bool have_display_ = false;
  const void* shown_ = nullptr;
  bool shown_black_ = true;
  bool presented_ = false;
  uint64_t tex_bytes_ = 0, buf_bytes_ = 0;

  // programs, samplers
  GLuint vs_ = 0, fs_ = 0, fs_ztex_ = 0, gs_line_ = 0, copy_vs_ = 0, copy_fs_ = 0;
  GLuint fs_dual_ = 0, fs_ztex_dual_ = 0;  // gx.frag -DDUAL_SRC: constant destination alpha (0.8.1)
#ifdef __APPLE__
  // The same four fragment shaders without the alpha test's discard, for the draws whose test keeps every pixel
  // (docs/RENDERER.md "macOS: MoltenVK", "Draws without discard"): [constant destination alpha][z texture]
  GLuint fs_keeps_all_[2][2] = {};
  Prog progs_[4][2][2];  // [constant destination alpha, + 2 without the discard][z texture][wide line]
#else
  Prog progs_[2][2][2];  // [constant destination alpha][z texture][wide line]
#endif
  GLuint copy_prog_ = 0;
  GLint copy_loc_[4] = {-1, -1, -1, -1};  // pc.src, pc.inv, pc.vf, pc.info
  std::unordered_map<SamplerDesc, GLuint, SamplerHash> samplers_;
  GLuint linear_clamp_ = 0, nearest_clamp_ = 0;
  SamplerDesc last_sampler_desc_[8];
  GLuint last_sampler_[8] = {};
  // ---- texture options and the shadow pass (0.4.0, gl_draw.cpp; docs/RENDERER.md "Texture options", "Shadow pass")
  float max_lod_bias_ = 2.0f;  // GL_MAX_TEXTURE_LOD_BIAS (detect_features): samplers' LOD bias within it
  // texture options: every sampler made so far is deleted (after the batch's draws that hold them are issued)
  void drop_samplers() override;
  // the shadow pass (backend.h begin_pass / end_pass): while it is on, its target's textures take the place of the
  // EFB's (efb_color_ / efb_depth_; edge smoothing's renderbuffers put aside in pass_ms_), so that draws, clears and
  // copies use them as they would the EFB, at the pass's pixels per native pixel (tsx / tsy); efb_fbo then gives the
  // context's framebuffer object of the pass target (pass_fbo_). [1]: the frame interpolation's replays (replay_).
  bool begin_pass(int mult, const Rect& native) override;
  void end_pass() override;
  struct PassTarget {
    Tex color, depth;  // (while a pass is on: the EFB's textures, swapped with these)
  };
  PassTarget pass_targets_[2];
  MsBuffers pass_ms_;
  struct PassClear {
    Rect r;
    bool color, alpha, depth;
    uint8_t rgba[4];
    uint32_t z;
  };
  std::vector<PassClear> pass_clears_;  // a pass's clears: done on the EFB too when it ends (as the console's EFB)
  bool pass_on_ = false;
  int pass_which_ = 0;
  int pass_sx_ = 1, pass_sy_ = 1;
  GLuint pass_fbo_[2][2] = {};           // [context: home_, other_][pass_targets_ index]
  uint64_t pass_fbo_serial_[2][2] = {};  // Tex::serial of the colour texture attached to each (0: none)
  int tsx() const { return pass_on_ ? pass_sx_ : scale_x_; }
  int tsy() const { return pass_on_ ? pass_sy_ : scale_y_; }
  GLuint pass_fbo(Ctx& c);           // the context's framebuffer object with the pass target's textures attached
  void pass_mipmaps(const Tex& t);   // levels 1.. of a mipmap copy made from level 0 (linear 2:1 blits)
  void free_pass_target(int which);  // its textures go (detached from the current context's framebuffer object)
  void destroy_pass_targets();       // shutdown (the main context current)

  // streaming
  Ring vring_, uring_;
  uint64_t vu_version_ = 0, pu_version_ = 0;
  size_t vu_off_ = ~size_t(0), pu_off_ = ~size_t(0);
  uint64_t vu_epoch_ = 0, pu_epoch_ = 0;
  std::vector<uint8_t> ustage_;  // the uniform blocks of a draw, staged for one write (draw)
  // the plain 4.1 path's batch of draws (flush_batch); with persistent rings (batching_ false) draws are issued at once
  bool batching_ = false;
  // draws per batch at most: the driver gets the frame's work as it is drawn (Grand Prix race, headless: frame 3.12
  // ms with 64, 3.19 ms with 128, 3.42 ms with 256, 4.8 ms with batches only cut by copies and presents)
  static constexpr size_t kBatchDraws = 64;
  std::vector<DrawCmd> batch_;
  uint64_t batch_serial_ = 1;                 // Tex::batch_mark of the textures the batch's draws sample
  uint64_t batches_ = 0, batched_draws_ = 0;  // FZGX_GL_VERBOSE: draws per batch at shutdown

  // thumbnails (request_thumbnail / take_thumbnail): scaled into thumb_tex_, read into thumb_pbo_ without waiting
  int thumb_req_w_ = 0, thumb_req_h_ = 0;
  Tex thumb_tex_;
  GLuint thumb_pbo_ = 0;
  size_t thumb_pbo_size_ = 0;
  GLsync thumb_fence_ = nullptr;
  int thumb_w_ = 0, thumb_h_ = 0;
  std::vector<uint8_t> thumb_ready_;
  int thumb_ready_w_ = 0, thumb_ready_h_ = 0;
  bool thumb_has_ = false;
  std::atomic<uint32_t> indicator_{0};

  // development timing (render.h timing()): GPU timestamps around each frame's work
  static constexpr int kTimeQueries = 4;
  GLuint time_q_[kTimeQueries][2] = {};
  bool time_open_ = false, time_pending_[kTimeQueries] = {};
  int time_next_ = 0;

  // frames in flight (end_of_frame): as the Vulkan backend's two frame contexts, the CPU runs at most this many frames
  // ahead of the GPU (a window's buffer swap throttles too, a headless run has nothing else that would)
  static constexpr int kFramesInFlight = 2;
  GLsync frame_fence_[kFramesInFlight] = {};
  int frame_next_ = 0;

  // the presenter thread (gl_present.cpp): swaps the window's buffers with a context of its own; the game's thread
  // composes each picture into one of the images and queues it (at most one waits while the presenter swaps)
  struct PresentJob {
    int img = -1;  // pres_img_ index (-1: none)
    GLuint tex = 0;
    GLsync ready = nullptr;  // the composition is done on the GPU
    int interval = 0;        // swap interval
    int w = 0, h = 0;
  };
  static constexpr int kPresentImages = 3;
  SDL_GLContext pres_ctx_ = nullptr;
  std::thread pres_thread_;
  std::mutex pres_mu_;  // guards the members below up to pres_swap_max_ns_
  std::condition_variable pres_cv_;
  bool pres_running_ = false, pres_failed_ = false, pres_quit_ = false;
  PresentJob pres_queued_;
  int pres_showing_ = -1;                  // the image the presenter reads now
  int pres_last_ = 0;                      // the image queued last
  GLsync pres_done_[kPresentImages] = {};  // the presenter's last blit of each image
  // FZGX_GL_VERBOSE: the presenter's time in the swaps
  uint64_t pres_swaps_ = 0, pres_swap_ns_ = 0, pres_swap_max_ns_ = 0;
  Tex pres_img_[kPresentImages];  // (game's thread only)
  PresentJob pres_pending_;       // composed, queued at the end of the present (game's thread)
  // ---- the window's picture (0.4.0, gl_present.cpp; docs/RENDERER.md "The window's picture"): the presentation
  // options (set_presentation)
  Presentation presentation_;
  // The window's picture into a ww x wh target: `target_tex` (attached to the context's copy framebuffer) or the
  // window's back buffer (0). Black, then the display image `img` (null: black only) at its aspect, flipped (the
  // window's rows grow upwards): the blit of before 0.4.0 while every option the blit cannot do is at its default, else
  // the window passes (present.frag); then the indicator square when `square`. The target stays bound for drawing.
  void compose_window(GLuint target_tex, int ww, int wh, const Tex* img, bool square);
  bool read_window_rgba(int ww, int wh, std::vector<uint8_t>& rgba, int& w, int& h) override;
  bool make_window_program();  // present.frag's program, made once on the current context (false: it failed)
  GLuint win_prog_ = 0;        // (shared by the contexts)
  GLint win_loc_[4] = {-1, -1, -1, -1};  // pc.rect, pc.size, pc.params, pc.info
  bool win_failed_ = false;    // the program could not be made: the window keeps the blit (reported once)
  Tex win_mid_;   // sharpening: the scaled picture (the picture's rectangle in size), read by the sharpening pass
  Tex win_read_;  // read_window_rgba's picture
};

}  // namespace fzgx::render::gl
