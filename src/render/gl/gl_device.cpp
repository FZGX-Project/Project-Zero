// OpenGL backend: contexts (through SDL3), features, the EFB, presentation, readback, peeks, thumbnails, diagnostics.
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gl_internal.h"
#include "stall_marker.h"

#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY
#define GL_MAX_TEXTURE_MAX_ANISOTROPY 0x84FF
#endif

namespace fzgx::render::gl {

namespace {

bool env_on(const char* name) {
  const char* e = std::getenv(name);
  return e && e[0] && e[0] != '0';
}

bool has_extension(const char* name) {
  GLint n = 0;
  glGetIntegerv(GL_NUM_EXTENSIONS, &n);
  for (GLint i = 0; i < n; i++) {
    const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, (GLuint)i));
    if (e && !std::strcmp(e, name)) return true;
  }
  return false;
}

// KHR_debug: driver errors (all messages with FZGX_GL_DEBUG=1) to stderr, which the session log records.
std::atomic<int> g_debug_messages{0};
bool g_debug_verbose = false;
constexpr int kMaxDebugMessages = 100;

void APIENTRY debug_cb(GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar* msg, const void*) {
  const bool error = type == GL_DEBUG_TYPE_ERROR;
  if (!error && !(g_debug_verbose && severity != GL_DEBUG_SEVERITY_NOTIFICATION)) return;
  const int n = g_debug_messages.fetch_add(1);
  if (n < kMaxDebugMessages) std::fprintf(stderr, "[opengl %s] %s\n", error ? "error" : "warning", msg);
  if (n + 1 == kMaxDebugMessages) std::fprintf(stderr, "render: OpenGL: further driver messages are not shown\n");
}

uint32_t vendor_id(const char* vendor) {
  const std::string v = vendor ? vendor : "";
  if (v.find("NVIDIA") != std::string::npos) return 0x10DE;
  if (v.find("ATI") != std::string::npos || v.find("AMD") != std::string::npos) return 0x1002;
  if (v.find("Intel") != std::string::npos) return 0x8086;
  if (v.find("Apple") != std::string::npos) return 0x106B;
  return 0;
}

}  // namespace

// ---- contexts and threads ---------------------------------------------------------------------------------------

GlBackend::Scope::Scope(GlBackend* b) : b_(b) {
  if (b->scope_depth_++ > 0) {  // a call from inside another one: its context is current
    ok_ = b->cur_ != nullptr;
    return;
  }
  if (!b->home_.ctx || b->lost_) {  // (a lost context: nothing is drawn any more, check_lost)
    ok_ = false;
    b->cur_ = nullptr;
    return;
  }
  if (std::this_thread::get_id() == b->home_thread_) {
    b->cur_ = &b->home_;
    if (b->other_fence_) {  // work of the other context (another thread's present): ordered before what follows
      glWaitSync(b->other_fence_, 0, GL_TIMEOUT_IGNORED);
      glDeleteSync(b->other_fence_);
      b->other_fence_ = nullptr;
    }
    b->release_attachments(b->home_);  // (an EFB destroyed while the other context was current)
    return;
  }
  // another thread (the main thread waits meanwhile; docs: gl_internal.h)
  if (!b->other_.ctx || !SDL_GL_MakeCurrent(b->second_context_window(), b->other_.ctx)) {
    if (!b->reported_thread_) {
      b->reported_thread_ = true;
      std::fprintf(stderr, "render: OpenGL: a renderer call from another thread was skipped (no context: %s)\n",
                   SDL_GetError());
    }
    ok_ = false;
    b->cur_ = nullptr;
    return;
  }
  foreign_ = true;
  if (b->other_calls_++ == 0)  // (once per session: what made the second context current, for the session log)
    std::fprintf(stderr, "render: OpenGL: renderer calls from another thread use the second context\n");
  b->cur_ = &b->other_;
  if (!b->other_.ready) b->make_ctx_objects(b->other_);
  if (b->home_fence_) glWaitSync(b->home_fence_, 0, GL_TIMEOUT_IGNORED);
  b->release_attachments(b->other_);  // (an EFB destroyed while the main context was current)
}

GlBackend::Scope::~Scope() {
  if (--b_->scope_depth_ > 0) return;
  if (foreign_) {
    b_->flush_batch();  // (the draws recorded meanwhile go out on this context)
    if (b_->other_fence_) glDeleteSync(b_->other_fence_);
    b_->other_fence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    SDL_GL_MakeCurrent(b_->win_, nullptr);
    b_->cur_ = nullptr;
  }
}

bool GlBackend::create_contexts() {
  if (headless_ && !SDL_WasInit(SDL_INIT_VIDEO)) {  // headless runs do not start SDL's video subsystem themselves
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
      std::fprintf(stderr, "render: OpenGL: SDL video could not start: %s\n", SDL_GetError());
      return false;
    }
    video_init_ = true;
  }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG |
                                                (env_on("FZGX_GL_DEBUG") ? SDL_GL_CONTEXT_DEBUG_FLAG : 0));
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
  // GPU resets (driver crash, timeout detection): the context reports them (glGetGraphicsResetStatus, check_lost)
  // instead of failing silently; a driver without the robustness extension of the window system makes the context
  // without it (below). Not on the plain 4.1 path.
  const bool reset_notification = !env_on("FZGX_GL_PLAIN41");
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_RESET_NOTIFICATION,
                      reset_notification ? SDL_GL_CONTEXT_RESET_LOSE_CONTEXT : SDL_GL_CONTEXT_RESET_NO_NOTIFICATION);
#ifdef __APPLE__
  // a context's update after a window change runs on the main thread: the presenter thread must not wait for it, the
  // main thread may be waiting for the presenter
  SDL_SetHint(SDL_HINT_MAC_OPENGL_ASYNC_DISPATCH, "1");
#endif
  if (headless_) {
    // the context needs a window: a hidden 1x1 one that is never shown (no depth / stencil: the EFB is an FBO)
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    own_window_ = SDL_CreateWindow("fzgx OpenGL", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!own_window_) {
      std::fprintf(stderr, "render: OpenGL: no window for the context: %s\n", SDL_GetError());
      return false;
    }
    win_ = own_window_;
  }
#if defined(__linux__)
  // the second context's own window (gl_internal.h, the top): made with the same attributes as the one above, so its
  // surface fits the contexts; without it the second context shares that window, which EGL refuses on another thread
  other_window_ = SDL_CreateWindow("fzgx OpenGL (second context)", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  if (!other_window_)
    std::fprintf(stderr, "render: OpenGL: no window for the second context (%s): it shares the main one\n",
                 SDL_GetError());
  // the main context's own window while the presenter thread holds the game's (gl_internal.h, the top; a window only)
  if (!headless_) {
    home_window_ = SDL_CreateWindow("fzgx OpenGL (main context)", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!home_window_)
      std::fprintf(stderr, "render: OpenGL: no window for the main context (%s): the game's thread swaps\n",
                   SDL_GetError());
  }
#endif
  home_.ctx = SDL_GL_CreateContext(win_);
  if (!home_.ctx && reset_notification) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_RESET_NOTIFICATION, SDL_GL_CONTEXT_RESET_NO_NOTIFICATION);
    home_.ctx = SDL_GL_CreateContext(win_);
  }
  if (!home_.ctx) {
    std::fprintf(stderr, "render: no OpenGL 4.1 core context: %s\n", SDL_GetError());
    return false;
  }
  // the context for calls from other threads: made now, while the main one is current, so that it shares its objects
  SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
  other_.ctx = SDL_GL_CreateContext(win_);
  // the presenter thread's (gl_present.cpp; a window only): the same attributes, in the same share group
  if (!headless_) {
    pres_ctx_ = SDL_GL_CreateContext(win_);
    if (!pres_ctx_)
      std::fprintf(stderr, "render: OpenGL: no context for the presenter thread (%s): the game's thread swaps\n",
                   SDL_GetError());
  }
  SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_RESET_NOTIFICATION, SDL_GL_CONTEXT_RESET_NO_NOTIFICATION);
  if (!other_.ctx)
    std::fprintf(stderr, "render: OpenGL: no second context (%s): renderer calls from other threads are skipped\n",
                 SDL_GetError());
  if (!SDL_GL_MakeCurrent(win_, home_.ctx)) {
    std::fprintf(stderr, "render: OpenGL: the context cannot be made current: %s\n", SDL_GetError());
    return false;
  }
  functions_ok_ = load_functions();
  return functions_ok_;
}

bool GlBackend::detect_features() {
  glGetIntegerv(GL_MAJOR_VERSION, &gl_major_);
  glGetIntegerv(GL_MINOR_VERSION, &gl_minor_);
  if (gl_major_ < 4 || (gl_major_ == 4 && gl_minor_ < 1)) {
    std::fprintf(stderr, "render: OpenGL %d.%d: 4.1 core needed\n", gl_major_, gl_minor_);
    return false;
  }
  const auto at_least = [this](int major, int minor) {
    return gl_major_ > major || (gl_major_ == major && gl_minor_ >= minor);
  };
  // development switch: the plain OpenGL 4.1 path (every optional feature off), as an older driver that offers only
  // OpenGL 4.1 runs it (the fallback for older drivers, Windows and Linux)
  plain41_ = env_on("FZGX_GL_PLAIN41");
  clip_control_ = !plain41_ && glClipControl && (at_least(4, 5) || has_extension("GL_ARB_clip_control"));
  buffer_storage_ = !plain41_ && glBufferStorage && (at_least(4, 4) || has_extension("GL_ARB_buffer_storage"));
  texture_storage_ = !plain41_ && glTexStorage2D && (at_least(4, 2) || has_extension("GL_ARB_texture_storage"));
  debug_output_ =
      !plain41_ && glDebugMessageCallback && glDebugMessageControl && (at_least(4, 3) || has_extension("GL_KHR_debug"));
  max_aniso_ = 0.0f;
  if (!plain41_ && (at_least(4, 6) || has_extension("GL_ARB_texture_filter_anisotropic") ||
                    has_extension("GL_EXT_texture_filter_anisotropic")))
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &max_aniso_);
  // the samplers' LOD bias within the driver's limit (core since OpenGL 1.4; the texture sharpness, 0.4.0)
  max_lod_bias_ = 2.0f;
  glGetFloatv(GL_MAX_TEXTURE_LOD_BIAS, &max_lod_bias_);
  if (!(max_lod_bias_ > 0.0f)) max_lod_bias_ = 2.0f;
  // what is not used must not be called by accident
  if (!clip_control_) glClipControl = nullptr;
  if (!buffer_storage_) glBufferStorage = nullptr;
  if (!texture_storage_) glTexStorage2D = nullptr;
  if (!debug_output_) glDebugMessageCallback = nullptr, glDebugMessageControl = nullptr;
  reset_status_ = !plain41_ && glGetGraphicsResetStatus &&
                  (at_least(4, 5) || has_extension("GL_KHR_robustness") || has_extension("GL_ARB_robustness"));
  if (!reset_status_) glGetGraphicsResetStatus = nullptr;
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size_);
  glGetIntegerv(GL_MAX_SAMPLES, &max_samples_);  // edge smoothing (gl_msaa.cpp)
  glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &ubo_align_);
  ubo_align_ = std::max<GLint>(ubo_align_, 16);
  g_debug_verbose = env_on("FZGX_GL_DEBUG");
  aliased_blends_ = env_on("FZGX_GL_EDGE_ALIASED_BLENDS");  // (development, gl_msaa.cpp)

  const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
  const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
  info_ = DeviceInfo{};
  info_.backend = "OpenGL";
  info_.gpu = renderer ? renderer : "";
  info_.type = "other";  // OpenGL does not say whether the GPU is discrete or integrated
  info_.driver = std::string(vendor ? vendor : "") + (version ? std::string(" ") + version : std::string());
  char api[64];
  std::snprintf(api, sizeof api, "%d.%d core%s", gl_major_, gl_minor_, plain41_ ? " (plain 4.1 path)" : "");
  info_.api = api;
  info_.vendor_id = vendor_id(vendor);
  info_.dual_source_blend = true;  // (core since OpenGL 3.3: gx.frag -DDUAL_SRC, gl_draw.cpp)
  if (env_on("FZGX_GL_VERBOSE"))
    std::fprintf(stderr,
                 "render: OpenGL %s on %s (%s): clip control %d, buffer storage %d, texture storage %d, debug %d, "
                 "anisotropy %.0f, reset status %d\n",
                 version ? version : "?", info_.gpu.c_str(), vendor ? vendor : "?", clip_control_, buffer_storage_,
                 texture_storage_, debug_output_, max_aniso_, reset_status_);
  return true;
}

// The context's own objects and fixed state (it must be current).
// The vertex attributes of GpuVertex at offset 0 of the buffer bound to GL_ARRAY_BUFFER, into the bound VAO.
void GlBackend::point_attributes() {
  constexpr GLsizei kStride = sizeof(GpuVertex);
  const auto f = [](size_t off) { return reinterpret_cast<const void*>(off); };
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, kStride, f(0));          // position
  glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, kStride, f(12));         // normal
  glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, kStride, f(24));         // binormal
  glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, kStride, f(36));         // tangent
  glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, f(48));  // colour 0
  glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, f(52));  // colour 1
  for (GLuint i = 0; i < 4; i++) glVertexAttribPointer(6 + i, 4, GL_FLOAT, GL_FALSE, kStride, f(56 + 16 * i));  // tex
  for (GLuint i = 0; i < 3; i++) glVertexAttribIPointer(10 + i, 4, GL_UNSIGNED_BYTE, kStride, f(120 + 4 * i));  // mtx
  for (GLuint i = 0; i < 13; i++) glEnableVertexAttribArray(i);
}

void GlBackend::make_ctx_objects(Ctx& c) {
  glGenVertexArrays(1, &c.vao);
  glBindVertexArray(c.vao);
  glBindBuffer(GL_ARRAY_BUFFER, vring_.buf);
  point_attributes();
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vring_.buf);  // (VAO state) indices come from the same ring
  glGenVertexArrays(1, &c.vao_empty);
  glGenVertexArrays(1, &c.vao_static);  // (its attributes are set by bind_static_vao)
  c.vao_static_buf = 0;
  glBindVertexArray(0);
  glGenFramebuffers(2, c.fbo_efb);
  glGenFramebuffers(1, &c.fbo_draw);
  glGenFramebuffers(1, &c.fbo_read);
  glGenFramebuffers(1, &c.fbo_resolve);  // (edge smoothing, gl_msaa.cpp)
  c.efb_serial[0] = c.efb_serial[1] = 0;
  c.resolve_serial = 0;
  glEnable(GL_PROGRAM_POINT_SIZE);
  glDisable(GL_DITHER);
  glDisable(GL_MULTISAMPLE);
  glFrontFace(GL_CCW);  // GX front faces are clockwise on the y-down screen = counter-clockwise in GL's y-up rows
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  if (clip_control_) glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
  if (debug_output_) {
    glEnable(GL_DEBUG_OUTPUT);
    if (g_debug_verbose) glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, nullptr, GL_FALSE);
    glDebugMessageCallback(debug_cb, nullptr);
  }
  c.ready = true;
  c.st = State{};
  Ctx* const prev = cur_;
  cur_ = &c;
  reset_state();
  cur_ = prev;
}

void GlBackend::destroy_ctx_objects(Ctx& c) {
  if (!c.ready) return;
  glDeleteVertexArrays(1, &c.vao);
  glDeleteVertexArrays(1, &c.vao_empty);
  glDeleteVertexArrays(1, &c.vao_static);
  glDeleteFramebuffers(2, c.fbo_efb);
  glDeleteFramebuffers(1, &c.fbo_draw);
  glDeleteFramebuffers(1, &c.fbo_read);
  glDeleteFramebuffers(1, &c.fbo_resolve);
  c.vao = c.vao_empty = c.vao_static = c.vao_static_buf = c.fbo_draw = c.fbo_read = c.fbo_resolve = 0;
  c.resolve_serial = 0;
  c.fbo_efb[0] = c.fbo_efb[1] = 0;
  c.ready = false;
}

// ---- lifecycle ----------------------------------------------------------------------------------------------------

// Development (tests/render/test_ui_overlay.cpp --gl-init-failure): FZGX_GL_FAIL_AT=<stage> makes init() fail right
// after that stage (context, features, buffers, programs, efb), as a driver that refuses something there would: the
// failed start's clean-up (shutdown) and the fallback to the other API in the same process are tested with it.
bool GlBackend::fail_at(const char* stage) {
  const char* e = std::getenv("FZGX_GL_FAIL_AT");
  if (!e || std::strcmp(e, stage) != 0) return false;
  std::fprintf(stderr, "render: OpenGL made to fail after its %s (FZGX_GL_FAIL_AT)\n", stage);
  return true;
}

bool GlBackend::init(SDL_Window* window, const Config& config) {
  cfg_ = config;
  headless_ = config.headless || !window;
  win_ = headless_ ? nullptr : window;
  scale_y_ = config.internal_scale;
  if (scale_y_ <= 0) {
    int pw = 0, ph = 480;
    if (win_) SDL_GetWindowSizeInPixels(win_, &pw, &ph);
    scale_y_ = (ph + 479) / 480;
  }
  scale_y_ = std::clamp(scale_y_, 1, 8);
  scale_x_ = efb_scale_x(scale_y_, config.wide_aspect);
  home_thread_ = std::this_thread::get_id();
  // the start's parts are timed for its line below (a driver that takes seconds to compile shows where)
  using Clock = std::chrono::steady_clock;
  const Clock::time_point t_start = Clock::now();
  if (!create_contexts() || fail_at("context")) return false;
  const Scope scope(this);
  if (!scope.ok() || !detect_features() || fail_at("features")) return false;
  const Clock::time_point t_contexts = Clock::now();
  if (!ring_init(vring_, 64u << 20) || !ring_init(uring_, 16u << 20)) return false;
  batching_ = !vring_.map;  // the plain 4.1 path: draws in batches (gl_draw.cpp flush_batch)
  make_ctx_objects(home_);
  if (fail_at("buffers")) return false;
  while (scale_x_ > scale_y_ && kEfbW * scale_x_ > max_texture_size_) scale_x_--;
  const Clock::time_point t_programs_start = Clock::now();
  if (!create_programs() || fail_at("programs")) return false;
  const Clock::time_point t_programs = Clock::now();
  white_ = make_tex(1, 1, 1, GL_RGBA8);
  const uint8_t white[4] = {255, 255, 255, 255};
  upload_texture_level(white_, 0, 1, 1, white);
  set_samples(config.msaa_samples, config.sample_shading);  // edge smoothing (gl_msaa.cpp): the EFB's samples
  samples_ = samples_req_;
  sample_shading_ = shading_req_;
  if (!create_efb_or_off() || fail_at("efb")) return false;  // (gl_msaa.cpp)
  SDL_GL_SetSwapInterval(!headless_ && cfg_.vsync ? 1 : 0);
  home_.swap_interval = !headless_ && cfg_.vsync ? 1 : 0;
  check_errors("init");
  presenter_start();
  // one line (the session log) for the whole start: the contexts (made and checked), the shaders and programs
  // (create_programs, gl_draw.cpp: compiled and linked by the driver, the slow part on some drivers) and the rest
  // (the buffers, the EFB, the presenter thread)
  int shaders = 0, programs = copy_prog_ ? 1 : 0;
  for (const GLuint s : {vs_, fs_, fs_ztex_, fs_dual_, fs_ztex_dual_, gs_line_, copy_vs_, copy_fs_})
    shaders += s ? 1 : 0;
#ifdef __APPLE__
  for (const auto& row : fs_keeps_all_)
    for (const GLuint s : row) shaders += s ? 1 : 0;
#endif
  for (const auto& plane : progs_)
    for (const auto& row : plane)
      for (const Prog& p : row) programs += p.id ? 1 : 0;
  const auto ms = [](Clock::duration d) {
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
  };
  const Clock::duration total = Clock::now() - t_start, contexts = t_contexts - t_start,
                        compiling = t_programs - t_programs_start;
  std::printf(
      "render: OpenGL started in %lld ms: contexts %lld ms, %d shaders and %d programs %lld ms, the rest %lld ms\n",
      ms(total), ms(contexts), shaders, programs, ms(compiling), ms(total) - ms(contexts) - ms(compiling));
  std::fflush(stdout);
  return true;
}

void GlBackend::shutdown() {
  presenter_stop();  // (a picture still queued is shown first)
  overlay_shutdown();
  if (home_.ctx && env_on("FZGX_GL_VERBOSE"))
    std::fprintf(stderr, "render: OpenGL: %llu renderer calls came from other threads\n",
                 (unsigned long long)other_calls_);
  if (home_.ctx) {
    // shutdown() runs on the main thread (render.h), where the main context is current
    if (std::this_thread::get_id() != home_thread_) SDL_GL_MakeCurrent(win_, home_.ctx);
    cur_ = &home_;
    if (functions_ok_ && !lost_) {
      flush_batch();
      if (batches_ && env_on("FZGX_GL_VERBOSE"))
        std::fprintf(stderr, "render: OpenGL: %llu draws in %llu batches (%.1f a batch)\n",
                     (unsigned long long)batched_draws_, (unsigned long long)batches_,
                     (double)batched_draws_ / (double)batches_);
      glFinish();
      for (Tex& t : textures_) free_tex(t);
      textures_.clear();
      free_ids_.clear();
      for (auto& [k, t] : displays_) free_tex(t);
      displays_.clear();
      display_order_.clear();
      free_tex(efb_color_);
      free_tex(efb_depth_);
      free_tex(efb_alt_color_);
      free_tex(efb_alt_depth_);
      free_ms(efb_ms_);  // (edge smoothing, gl_msaa.cpp)
      free_ms(efb_alt_ms_);
      destroy_pass_targets();  // the shadow pass's textures and framebuffer objects (gl_draw.cpp)
      release_peek_buffer();
      for (StaticBuf& b : statics_)
        if (b.buf) glDeleteBuffers(1, &b.buf);
      statics_.clear();
      free_statics_.clear();
      free_tex(white_);
      free_tex(thumb_tex_);
      presenter_free_images();
      if (thumb_pbo_) glDeleteBuffers(1, &thumb_pbo_);
      thumb_pbo_ = 0;
      if (thumb_fence_) glDeleteSync(thumb_fence_);
      thumb_fence_ = nullptr;
      for (auto& q : time_q_)
        if (q[0]) glDeleteQueries(2, q), q[0] = q[1] = 0;
      for (GLsync& s : frame_fence_)
        if (s) glDeleteSync(s), s = nullptr;
      for (GLsync* s : {&home_fence_, &other_fence_})
        if (*s) glDeleteSync(*s), *s = nullptr;
      destroy_post_aa();  // post-process smoothing (gl_postaa.cpp)
      destroy_programs();
      ring_free(vring_);
      ring_free(uring_);
      destroy_ctx_objects(home_);
    }
    SDL_GL_MakeCurrent(win_, nullptr);
    if (other_.ctx) SDL_GL_DestroyContext(other_.ctx);  // (its FBOs and VAOs go with it)
    if (pres_ctx_) SDL_GL_DestroyContext(pres_ctx_);
    SDL_GL_DestroyContext(home_.ctx);
    home_ = Ctx{};
    other_ = Ctx{};
    pres_ctx_ = nullptr;
  }
  cur_ = nullptr;
  if (own_window_) SDL_DestroyWindow(own_window_);
  own_window_ = nullptr;
#if defined(__linux__)
  if (other_window_) SDL_DestroyWindow(other_window_);
  other_window_ = nullptr;
  if (home_window_) SDL_DestroyWindow(home_window_);
  home_window_ = nullptr;
#endif
  win_ = nullptr;
  if (video_init_) SDL_QuitSubSystem(SDL_INIT_VIDEO);
  video_init_ = false;
}

// ---- EFB ----------------------------------------------------------------------------------------------------------

bool GlBackend::create_efb() {
  efb_gen_++;
  const int w = kEfbW * scale_x_, h = kEfbH * scale_y_;
  efb_color_ = make_tex(w, h, 1, GL_RGBA8);
  efb_depth_ = make_tex(w, h, 1, GL_DEPTH_COMPONENT32F);
  if (!efb_color_.id || !efb_depth_.id) return false;
  if (!create_efb_ms()) return false;  // edge smoothing: the renderbuffers draws render into (gl_msaa.cpp)
  bind_draw_fbo(efb_fbo(*cur_));
  const GLenum status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
  if (status != GL_FRAMEBUFFER_COMPLETE) {
    std::fprintf(stderr, "render: OpenGL: the EFB (%dx%d) is not a complete framebuffer (0x%04X)\n", w, h, status);
    return false;
  }
  no_raster_ops();
  set_color_mask(15);
  set_depth(false, true, st().depth_func);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClearDepth(1.0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  resolved_.forget();  // (edge smoothing: the textures were not cleared, they are resolved at their first read)
  resolved_depth_.forget();
  return true;
}

void GlBackend::destroy_efb() {
  forget_efb(efb_color_);
  free_tex(efb_color_);
  free_tex(efb_depth_);
  free_ms(efb_ms_);
}

void GlBackend::forget_efb(const Tex& color) {
  if (!color.serial) return;
  for (Ctx* c : {&home_, &other_}) {
    for (int i = 0; i < 2; i++)
      if (c->efb_serial[i] == color.serial) c->efb_serial[i] = 0, c->detach |= (uint8_t)(1u << i);
    if (c->resolve_serial == color.serial) c->resolve_serial = 0, c->detach |= 4u;
    if (c == cur_) release_attachments(*c);
  }
}

// GL detaches a deleted texture or renderbuffer only from the framebuffer objects bound in the current context; one
// still attached to another framebuffer object stays alive, video memory and all, until that attachment changes. The
// EFB's framebuffer objects are bound only while they are used (the resolve's only during a resolve or a peek), so they
// let a destroyed EFB's images go themselves: otherwise the last multisampled EFB's resolve textures (8 bytes a pixel)
// or renderbuffers stayed allocated after edge smoothing was switched off.
void GlBackend::release_attachments(Ctx& c) {
  if (!c.detach || !c.ready) return;
  const GLuint fbos[3] = {c.fbo_efb[0], c.fbo_efb[1], c.fbo_resolve};
  for (int i = 0; i < 3; i++) {
    if (!(c.detach & (1u << i))) continue;
    bind_draw_fbo(fbos[i]);
    // (texture 0 detaches whatever the attachment point holds, a texture or a renderbuffer)
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
  }
  c.detach = 0;
}

// The context's framebuffer object with the current EFB textures attached. Each context has two: one for the game's
// EFB and one for the frame interpolation's second EFB (set_replay_target swaps the two pairs of textures), so that
// switching between them only binds another framebuffer. An EFB made again (another internal resolution) is attached
// to the slot that does not hold the other EFB.
GLuint GlBackend::efb_fbo(Ctx& c) {
  if (pass_on_) return pass_fbo(c);  // the shadow pass (gl_draw.cpp): its target takes the EFB's place
  for (int i = 0; i < 2; i++)
    if (c.efb_serial[i] && c.efb_serial[i] == efb_color_.serial) return c.fbo_efb[i];
  const int i = efb_alt_color_.serial && c.efb_serial[0] == efb_alt_color_.serial ? 1 : 0;
  bind_draw_fbo(c.fbo_efb[i]);
  if (efb_ms_.color) {  // edge smoothing: the multisampled renderbuffers (gl_msaa.cpp)
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, efb_ms_.color);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, efb_ms_.depth);
  } else {
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, efb_color_.id, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, efb_depth_.id, 0);
  }
  c.efb_serial[i] = efb_color_.serial;
  return c.fbo_efb[i];
}

bool GlBackend::set_scale(int scale_x, int scale_y) {
  const Scope scope(this);
  if (!scope.ok()) return false;
  scale_y = std::clamp(scale_y, 1, 8);
  scale_x = std::clamp(scale_x, scale_y, kMaxScaleX);
  while (scale_x > scale_y && kEfbW * scale_x > max_texture_size_) scale_x--;
  const bool same_samples = samples_req_ == samples_ && shading_req_ == sample_shading_;  // (set_samples)
  if (scale_x == scale_x_ && scale_y == scale_y_ && efb_color_.id && same_samples) return true;
  flush_batch();
  destroy_efb();
  // the frame interpolation's second EFB (gl_interp.cpp) has the old size and samples: given back (outside a replay),
  // set_replay_target(on) makes it again when a replay needs it, its video memory is free until then (with MSAA 8x at
  // 3840x1344 the renderbuffers alone are 330 MB). A switch to the fixed 60 frame rate gives it back too
  // (drop_replay_target, from render::set_interpolation(false)).
  drop_replay_target();
  scale_x_ = scale_x;
  scale_y_ = scale_y;
  samples_ = samples_req_;
  sample_shading_ = shading_req_;
  return create_efb_or_off();  // (gl_msaa.cpp: without edge smoothing when its renderbuffers cannot be made)
}

float GlBackend::shown_aspect() const {
  auto it = have_display_ ? displays_.find(presented_ && shown_ ? shown_ : last_display_) : displays_.end();
  return it != displays_.end() && it->second.shown_at > 0.0f ? it->second.shown_at : display_aspect_;
}

// ---- frames and presentation -------------------------------------------------------------------------------------

// The main context's work so far is flushed and fenced: the other context (another thread's present) waits for it.
void GlBackend::fence_home() {
  if (cur_ != &home_) return;
  if (home_fence_) glDeleteSync(home_fence_);
  home_fence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  glFlush();
}

void GlBackend::end_of_frame() {
  gpu_time_end();
  // the context's health once a second (kHealthEvery presents): GL errors without KHR_debug, a GPU reset.
  // glGetError and glGetGraphicsResetStatus wait for the driver's own thread to catch up with the frame's commands
  // (measured: ~0.2 ms a frame each; at every present they were most of the present's time at fixed 60)
  if (++health_count_ >= kHealthEvery) {
    health_count_ = 0;
    // (the stall catcher's markers, stall_marker.h: around the calls that can wait)
    const stall::Block blocked("gl error and reset check (waits for the driver's thread)");
    check_errors("frame");
    check_lost();
  }
  if (lost_) return;
  fence_home();
  if (cur_ != &home_) return;
  // at most kFramesInFlight frames queued: wait until the GPU finished the frame that many presents ago
  GLsync& f = frame_fence_[frame_next_];
  if (f) {
    const stall::Block blocked("gl fence wait (the GPU still draws an older frame)");
    while (glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull) == GL_TIMEOUT_EXPIRED) {
    }
    glDeleteSync(f);
  }
  f = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  frame_next_ = (frame_next_ + 1) % kFramesInFlight;
}

void GlBackend::check_errors(const char* where) {
  if (debug_output_ || !glGetError) return;  // KHR_debug reports errors as they happen
  for (int n = 0; n < 16; n++) {
    const GLenum e = glGetError();
    if (e == GL_NO_ERROR) break;
    if (e == GL_CONTEXT_LOST) {  // (4.5) the GPU was reset
      lost_ = true;
      check_lost();
      return;
    }
    if (errors_reported_ < kMaxDebugMessages)
      std::fprintf(stderr, "render: OpenGL error 0x%04X (found at the end of: %s)\n", e, where);
    errors_reported_++;
  }
}

// The context was lost (a GPU reset: driver crash or timeout detection), as glGetGraphicsResetStatus or glGetError
// say: reported once in the session log; from then on every call does nothing (the window keeps its last picture, the
// game runs on), as the Vulkan backend after VK_ERROR_DEVICE_LOST.
bool GlBackend::check_lost() {
  GLenum status = GL_NO_ERROR;
  if (!lost_ && reset_status_) {
    status = glGetGraphicsResetStatus();
    lost_ = status != GL_NO_ERROR;
  }
  if (lost_ && !reported_lost_) {
    reported_lost_ = true;
    std::fprintf(stderr,
                 "render: error: the OpenGL context was lost (driver crash or GPU reset%s); the picture stops\n",
                 status == GL_GUILTY_CONTEXT_RESET     ? ", caused by this program's GPU work"
                 : status == GL_INNOCENT_CONTEXT_RESET ? ", caused by another program"
                                                       : "");
  }
  return lost_;
}

void GlBackend::present(bool black) {
  const Scope scope(this);
  if (!scope.ok()) {
    overlay_ = nullptr;
    return;
  }
  flush_batch();
  const Tex* img = nullptr;
  if (!black && have_display_) {
    auto it = displays_.find(last_display_);
    if (it != displays_.end()) img = &it->second;
  }
  shown_ = img ? last_display_ : nullptr;
  shown_black_ = img == nullptr;
  presented_ = true;
  collect_thumbnail();
  if (img && thumb_req_w_ > 0) record_thumbnail(*img);
  if (!headless_) present_to_window(img);
  overlay_ = nullptr;  // the UI's draw data is drawn once (also when the window could not show it)
  end_of_frame();
  presenter_submit();
}

// render.h present_paused: the picture of the last present again (not a display copy made since), with the overlay.
void GlBackend::present_paused() {
  const Scope scope(this);
  if (headless_ || !scope.ok()) {
    overlay_ = nullptr;
    return;
  }
  flush_batch();
  const Tex* img = nullptr;
  if (!shown_black_ && shown_) {
    auto it = displays_.find(shown_);
    if (it != displays_.end()) img = &it->second;
  }
  present_to_window(img);
  overlay_ = nullptr;
  end_of_frame();
  presenter_submit();
}

// present() without the window (frame pacing, docs/FRAMERATE.md): the picture becomes the shown one.
void GlBackend::commit(bool black) {
  const Scope scope(this);
  if (!scope.ok()) return;
  flush_batch();
  const Tex* img = nullptr;
  if (!black && have_display_) {
    auto it = displays_.find(last_display_);
    if (it != displays_.end()) img = &it->second;
  }
  shown_ = img ? last_display_ : nullptr;
  shown_black_ = img == nullptr;
  presented_ = true;
  collect_thumbnail();
  if (img && thumb_req_w_ > 0) record_thumbnail(*img);
  end_of_frame();
}

// ---- readback -----------------------------------------------------------------------------------------------------

bool GlBackend::read_texture(const Tex& t, std::vector<uint8_t>& out, const Rect* part) {
  if (!t.id || t.w <= 0 || t.h <= 0) return false;
  const Rect r = part ? *part : Rect{0, 0, t.w, t.h};
  if (r.x < 0 || r.y < 0 || r.w <= 0 || r.h <= 0 || r.x + r.w > t.w || r.y + r.h > t.h) return false;
  out.resize((size_t)r.w * r.h * 4);
  const stall::Block blocked("GL readback (a picture read by the CPU)");
  bind_read_fbo(cur_->fbo_read);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.id, 0);
  // row 0 = the top row, as Vulkan (the textures hold their rows top-down: a part's y counts from the top too)
  glReadPixels(r.x, r.y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
  return true;
}

bool GlBackend::read_last_frame_rgba(std::vector<uint8_t>& rgba, int& w, int& h) {
  const Scope scope(this);
  if (!scope.ok()) return false;
  flush_batch();
  auto it = have_display_ ? displays_.find(presented_ && shown_ ? shown_ : last_display_) : displays_.end();
  if (presented_ && shown_black_) {  // the last present showed black
    w = it != displays_.end() ? it->second.w : 640 * scale_x_;
    h = it != displays_.end() ? it->second.h : 480 * scale_y_;
    rgba.assign((size_t)w * h * 4, 0);
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    return true;
  }
  if (it == displays_.end()) return false;
  w = it->second.w;
  h = it->second.h;
  return read_texture(it->second, rgba);
}

bool GlBackend::read_efb_rgba(std::vector<uint8_t>& rgba, int& w, int& h) {
  const Scope scope(this);
  if (!scope.ok()) return false;
  flush_batch();
  w = efb_color_.w;
  h = efb_color_.h;
  resolve_efb_all();  // edge smoothing (gl_msaa.cpp)
  return read_texture(efb_color_, rgba);
}

// An EFB copy read back into game memory (gx.h GXPortCopyToMemory): the copy's texture, level 0, read as
// read_last_frame_rgba reads a display image - this backend's context made current (Scope), the pending batch of
// draws issued (flush_batch), then glReadPixels, which waits for the GPU. Works on the plain OpenGL 4.1 path too (no
// optional feature is used).
bool GlBackend::texture_size(TexId id, int& w, int& h) {
  if (!id || id > textures_.size() || !textures_[id - 1].id) return false;
  w = textures_[id - 1].w;
  h = textures_[id - 1].h;
  return true;
}

bool GlBackend::read_texture_rgba(TexId id, const Rect& part, std::vector<uint8_t>& rgba) {
  const Scope scope(this);
  if (!scope.ok()) return false;
  flush_batch();
  if (!id || id > textures_.size()) return false;
  const Tex& t = textures_[id - 1];
  if (!t.id) return false;
  return read_texture(t, rgba, &part) && !check_lost();
}

// EFB peeks (docs/RENDERER.md "Peeks"): the first peek after the EFB changed reads the whole colour and depth buffers
// back at once, into a pixel pack buffer (colour RGBA8, then depth as floats) that stays mapped for the CPU; further
// peeks read single pixels of that mapping until the next draw or clear (as the Vulkan backend's host-visible copy: no
// copy of the whole picture into CPU memory, ~10 MB at scale 2). The map waits for the GPU once.
bool GlBackend::snapshot_efb() {
  if (peek_gen_ == efb_gen_ && peek_map_) return true;
  const stall::Block blocked("EFB peek snapshot (the game reads EFB pixels)");
  flush_batch();
  const int w = efb_color_.w, h = efb_color_.h;
  if (!efb_color_.id || !efb_depth_.id) return false;
  const size_t color_bytes = (size_t)w * h * 4, bytes = color_bytes + (size_t)w * h * 4;
  if (!peek_pbo_) glGenBuffers(1, &peek_pbo_);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, peek_pbo_);
  if (peek_map_) glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
  peek_map_ = nullptr;
  if (peek_pbo_size_ < bytes) {
    glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)bytes, nullptr, GL_STREAM_READ);
    buf_bytes_ += bytes - peek_pbo_size_;
    peek_pbo_size_ = bytes;
  }
  // (edge smoothing: the resolved textures, gl_msaa.cpp; glReadPixels cannot read a multisampled framebuffer)
  if (efb_ms_.color) {
    resolve_efb_all();
    bind_read_fbo(resolve_fbo(*cur_));
  } else {
    bind_read_fbo(efb_fbo(*cur_));
  }
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glReadPixels(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, reinterpret_cast<void*>(color_bytes));
  peek_map_ =
      static_cast<const uint8_t*>(glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_READ_BIT));
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  if (!peek_map_) return false;
  peek_w_ = w;
  peek_h_ = h;
  peek_gen_ = efb_gen_;
  return true;
}

// The peek buffer is unmapped (before GL may write it: shutdown).
void GlBackend::release_peek_buffer() {
  if (!peek_pbo_) return;
  if (peek_map_) {
    glBindBuffer(GL_PIXEL_PACK_BUFFER, peek_pbo_);
    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  }
  peek_map_ = nullptr;
  glDeleteBuffers(1, &peek_pbo_);
  buf_bytes_ -= peek_pbo_size_;
  peek_pbo_ = 0;
  peek_pbo_size_ = 0;
}

// The sample a peek at native pixel (x, y) reads: the centre sample of the pixel (as Vulkan).
size_t GlBackend::peek_index(int x, int y) const {
  const int px = std::clamp(x * scale_x_ + scale_x_ / 2, 0, peek_w_ - 1);
  const int py = std::clamp(y * scale_y_ + scale_y_ / 2, 0, peek_h_ - 1);
  return (size_t)py * peek_w_ + (size_t)px;
}

bool GlBackend::peek_color(int x, int y, uint8_t rgba[4]) {
  const Scope scope(this);
  if (!scope.ok() || !snapshot_efb()) return false;
  std::memcpy(rgba, peek_map_ + peek_index(x, y) * 4, 4);
  return true;
}

bool GlBackend::peek_depth(int x, int y, uint32_t& z24) {
  const Scope scope(this);
  if (!scope.ok() || !snapshot_efb()) return false;
  float z;
  std::memcpy(&z, peek_map_ + (size_t)peek_w_ * peek_h_ * 4 + peek_index(x, y) * 4, 4);
  z24 = (uint32_t)std::clamp((double)z * 16777215.0 + 0.5, 0.0, 16777215.0);  // (as Vulkan)
  return true;
}

// ---- diagnostics: thumbnails, resources, GPU time ---------------------------------------------------------------

// `src` (the presented display copy) scaled into thumb_tex_ and read into a pixel buffer without waiting;
// collect_thumbnail() picks it up once the GPU is done (a later present).
void GlBackend::record_thumbnail(const Tex& src) {
  const int w = thumb_req_w_, h = thumb_req_h_;
  thumb_req_w_ = thumb_req_h_ = 0;
  if (thumb_fence_) return;  // one at a time
  if (!thumb_tex_.id || thumb_tex_.w != w || thumb_tex_.h != h) {
    free_tex(thumb_tex_);
    thumb_tex_ = make_tex(w, h, 1, GL_RGBA8);
    if (!thumb_tex_.id) return;
  }
  Ctx& c = *cur_;
  no_raster_ops();
  set_color_mask(15);
  bind_read_fbo(c.fbo_read);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, src.id, 0);
  bind_draw_fbo(c.fbo_draw);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, thumb_tex_.id, 0);
  glBlitFramebuffer(0, 0, src.w, src.h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  const size_t bytes = (size_t)w * h * 4;
  if (!thumb_pbo_) glGenBuffers(1, &thumb_pbo_);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, thumb_pbo_);
  if (thumb_pbo_size_ < bytes) {
    glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)bytes, nullptr, GL_STREAM_READ);
    buf_bytes_ += bytes - thumb_pbo_size_;
    thumb_pbo_size_ = bytes;
  }
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, thumb_tex_.id, 0);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  thumb_fence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  thumb_w_ = w;
  thumb_h_ = h;
}

void GlBackend::collect_thumbnail() {
  if (!thumb_fence_) return;
  const GLenum r = glClientWaitSync(thumb_fence_, 0, 0);
  if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) return;
  glDeleteSync(thumb_fence_);
  thumb_fence_ = nullptr;
  const size_t bytes = (size_t)thumb_w_ * thumb_h_ * 4;
  glBindBuffer(GL_PIXEL_PACK_BUFFER, thumb_pbo_);
  if (const void* p = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_READ_BIT)) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    thumb_ready_.assign(b, b + bytes);
    thumb_ready_w_ = thumb_w_;
    thumb_ready_h_ = thumb_h_;
    thumb_has_ = true;
    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
  }
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

bool GlBackend::take_thumbnail(std::vector<uint8_t>& rgba, int& w, int& h) {
  const Scope scope(this);
  if (scope.ok()) collect_thumbnail();
  if (!thumb_has_) return false;
  thumb_has_ = false;
  rgba.swap(thumb_ready_);
  w = thumb_ready_w_;
  h = thumb_ready_h_;
  return true;
}

void GlBackend::add_resources(Resources& r) {
  r.textures = textures_.size() - free_ids_.size();
  r.displays = displays_.size();
  r.pipelines = (copy_prog_ ? 1 : 0);
  for (auto& plane : progs_)
    for (auto& row : plane)
      for (const Prog& p : row) r.pipelines += p.id ? 1 : 0;
  r.samplers = samplers_.size();
  r.pending_frees = 0;  // the driver frees deleted objects once the GPU is done with them
  r.gpu_bytes = tex_bytes_ + buf_bytes_;
  // OpenGL has no memory blocks of its own (the driver allocates every object): the "blocks" are the backend's
  // long-lived objects - the EFBs (with edge smoothing's renderbuffers), the white texture, the thumbnail's texture,
  // the streaming rings, the pixel buffers and the static buffers -, whose number stays flat over a session (a leak
  // shows there; tools/perf/longplay_report.py allows 4 more), while the textures and display images come and go with
  // the game's scenes
  uint64_t blocks = 0, block_bytes = 0;
  for (const Tex* t : {&efb_color_, &efb_depth_, &efb_alt_color_, &efb_alt_depth_, &white_, &thumb_tex_})
    if (t->id) blocks++, block_bytes += t->bytes;
  for (const MsBuffers* m : {&efb_ms_, &efb_alt_ms_})  // edge smoothing's renderbuffers (gl_msaa.cpp)
    if (m->color) blocks += 2, block_bytes += m->bytes;
  for (const Ring* g : {&vring_, &uring_})
    if (g->buf) blocks++, block_bytes += g->size;
  if (peek_pbo_) blocks++, block_bytes += peek_pbo_size_;
  if (thumb_pbo_) blocks++, block_bytes += thumb_pbo_size_;
  for (const StaticBuf& b : statics_)
    if (b.buf) blocks++, block_bytes += b.bytes;
  r.gpu_allocations = r.textures + r.displays + blocks;
  r.gpu_block_bytes = block_bytes;
  r.gpu_blocks = blocks;
}

// GPU time of each frame's work (render.h timing()): timestamps at the first command after a present and at the
// present, read when the GPU has passed them (main context only: query objects are not shared).
void GlBackend::gpu_time_begin() {
  if (time_open_ || cur_ != &home_ || !timing_enabled()) return;
  const int i = time_next_;
  if (time_pending_[i]) return;  // still waiting for an older measurement: this frame is not measured
  if (!time_q_[i][0]) glGenQueries(2, time_q_[i]);
  glQueryCounter(time_q_[i][0], GL_TIMESTAMP);
  time_open_ = true;
}

void GlBackend::gpu_time_end() {
  if (cur_ != &home_) return;
  Timing& tm = timing_mut();
  for (int i = 0; i < kTimeQueries; i++) {
    if (!time_pending_[i]) continue;
    GLint avail = 0;
    glGetQueryObjectiv(time_q_[i][1], GL_QUERY_RESULT_AVAILABLE, &avail);
    if (!avail) continue;
    GLuint64 t0 = 0, t1 = 0;
    glGetQueryObjectui64v(time_q_[i][0], GL_QUERY_RESULT, &t0);
    glGetQueryObjectui64v(time_q_[i][1], GL_QUERY_RESULT, &t1);
    if (t1 > t0) tm.gpu_ns += t1 - t0;
    tm.gpu_submits++;
    time_pending_[i] = false;
  }
  if (time_open_) {
    glQueryCounter(time_q_[time_next_][1], GL_TIMESTAMP);
    time_pending_[time_next_] = true;
    time_next_ = (time_next_ + 1) % kTimeQueries;
    time_open_ = false;
  }
}

}  // namespace fzgx::render::gl
