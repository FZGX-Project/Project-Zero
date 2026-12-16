// Host interface of the renderer (render.h): backend lifetime, presentation, readback, statistics.
#include "render.h"

#include <SDL3/SDL_video.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "backend.h"
#include "gx/gx_internal.h"

namespace fzgx::render {

namespace {

Backend* g_backend = nullptr;
BackendKind g_backend_kind = BackendKind::Vulkan;  // of g_backend (backend_name)
Stats g_stats;
bool g_frame_pending = false;
uint64_t g_frame = 1;
std::function<void(std::function<void()>)> g_dispatch;
// the pictures' aspect (set_display_aspect): stamped onto every display copy
std::atomic<float> g_display_aspect{4.0f / 3.0f};
// the EFB's size: the requested internal scale (0 = from the window's height), the ultrawide aspect, and a change
// waiting for the end of the frame being drawn (set_internal_scale / set_wide_aspect)
SDL_Window* g_window = nullptr;
int g_scale_request = 1;
float g_wide_aspect = 0.0f;
// edge smoothing (set_edge_smoothing): asked for, and what the backend was last given
int g_samples_request = 1, g_samples_given = 1;
bool g_shading_request = false, g_shading_given = false;
bool g_efb_size_pending = false;
uint64_t g_draws_at_copy = 0, g_copies_at_copy = 0;  // Stats::draws / efb_copies at the last display copy
std::atomic<PostAA> g_post_aa{PostAA::Off};  // post-process smoothing set (post_smoothing)

int resolve_scale_y(int scale) {
  if (scale <= 0) {
    int pw = 0, ph = 480;
    if (g_window) SDL_GetWindowSizeInPixels(g_window, &pw, &ph);
    scale = (ph + 479) / 480;
  }
  return std::clamp(scale, 1, 8);
}

// Makes the EFB the size the settings ask for (backend.h efb_scale_x) if it is not.
void apply_efb_size() {
  g_efb_size_pending = false;
  if (!g_backend) return;
  const int sy = resolve_scale_y(g_scale_request), sx = efb_scale_x(sy, g_wide_aspect);
  const bool samples_same = g_samples_request == g_samples_given && g_shading_request == g_shading_given;
  if (sx == g_backend->scale_x() && sy == g_backend->scale_y() && samples_same) return;
  gx::flush();
  // The samples asked for go to the backend at every remake, also when only the size changes: set_samples only records
  // them (and is true when they differ from what the EFB has), the following set_scale makes the EFB with them, once
  // for a change of both. So edge smoothing that went off because its multisampled EFB could not be made (video
  // memory: create_efb_or_off) is tried again when the EFB is made at another size, instead of staying off while the
  // setting still shows the mode.
  g_samples_given = g_samples_request, g_shading_given = g_shading_request;
  const bool samples_differ = g_backend->set_samples(g_samples_request, g_shading_request);
  if (!samples_differ && sx == g_backend->scale_x() && sy == g_backend->scale_y()) return;
  const int had = g_backend->samples();
  const bool had_shading = g_backend->sample_shading();
  g_backend->set_scale(sx, sy);
  // the log says what edge smoothing runs from now on when that changed (a fallback says why itself)
  const int n = g_backend->samples();
  if (n != had || g_backend->sample_shading() != had_shading) {
    if (n > 1)
      std::printf("render: edge smoothing: %s %dx\n", g_backend->sample_shading() ? "supersampling" : "MSAA", n);
    else
      std::printf("render: edge smoothing: off\n");
    std::fflush(stdout);
  }
}

// set_internal_scale / set_wide_aspect: at once between frames, else after the next display copy.
void request_efb_size() {
  if (!g_backend) return;
  if (g_stats.draws != g_draws_at_copy || g_stats.efb_copies != g_copies_at_copy) {
    g_efb_size_pending = true;
    return;
  }
  apply_efb_size();
}

}  // namespace

namespace gx {

Backend* backend() { return g_backend; }
Stats& stats_mut() { return g_stats; }

void run_interrupt(void (*fn)(uint16_t), uint16_t token) {
  if (g_dispatch)
    g_dispatch([fn, token] { fn(token); });
  else
    fn(token);
}

void run_interrupt_done(GXDrawDoneCallback fn) {
  if (g_dispatch)
    g_dispatch([fn] { fn(); });
  else
    fn();
}

float copy_aspect() { return g_display_aspect.load(); }

void apply_pending_efb_size() {
  if (g_efb_size_pending) apply_efb_size();
}

void on_display_copy(const void*) {
  g_draws_at_copy = g_stats.draws;
  g_copies_at_copy = g_stats.efb_copies;
  g_frame_pending = true;
  g_stats.frames++;
  g_frame++;
  texture_new_frame();
}

uint64_t frame_number() { return g_frame; }

namespace timing {

bool g_enabled = false;
namespace {
Timing g_timing;
int g_stage = -1;
std::chrono::steady_clock::time_point g_t0;
}  // namespace

int enter(Stage stage) {
  const auto t = std::chrono::steady_clock::now();
  if (g_stage >= 0) g_timing.cpu_ns[g_stage] += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t - g_t0).count();
  g_t0 = t;
  const int prev = g_stage;
  g_stage = (int)stage;
  return prev;
}

void leave(int previous) {
  const auto t = std::chrono::steady_clock::now();
  if (g_stage >= 0) g_timing.cpu_ns[g_stage] += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t - g_t0).count();
  g_t0 = t;
  g_stage = previous;
}

Timing& mut() { return g_timing; }

}  // namespace timing

}  // namespace gx

Timing& timing_mut() { return gx::timing::mut(); }
void set_timing(bool enabled) { gx::timing::g_enabled = enabled; }
bool timing_enabled() { return gx::timing::g_enabled; }
const Timing& timing() { return gx::timing::mut(); }

bool init(SDL_Window* window, const Config& config) {
  if (g_backend) shutdown();
  Config c = config;
  if (const char* e = std::getenv("FZGX_VK_VALIDATE")) c.validation = c.validation || (e[0] && e[0] != '0');
  g_window = c.headless ? nullptr : window;
  g_scale_request = c.internal_scale;
  g_wide_aspect = c.wide_aspect;
  // edge smoothing (the backend makes its EFB with Config::msaa_samples / sample_shading) and post-process smoothing
  const int samples = c.msaa_samples;
  g_samples_request = g_samples_given = samples == 2 || samples == 4 || samples == 8 ? samples : 1;
  g_shading_request = g_shading_given = g_samples_given > 1 && c.sample_shading;
  c.msaa_samples = g_samples_given;
  c.sample_shading = g_shading_given;
  g_post_aa.store(c.post_aa);
  g_efb_size_pending = false;
  c.internal_scale = resolve_scale_y(c.internal_scale);  // the backend gets the chosen scale (>= 1)
  const bool opengl = c.backend == BackendKind::OpenGL;
  Backend* be = opengl ? create_opengl_backend() : create_vulkan_backend();
  if (!be || !be->init(window, c)) {
    if (be) {
      be->shutdown();
      delete be;
    }
    std::fprintf(stderr,
                 opengl ? "render: no usable OpenGL 4.1 core context\n" : "render: no usable Vulkan 1.3 device\n");
    return false;
  }
  g_backend = be;
  g_backend_kind = c.backend;
  g_frame_pending = false;
  g_draws_at_copy = g_stats.draws;
  g_copies_at_copy = g_stats.efb_copies;
  g_backend->set_post_aa(c.post_aa);  // post-process smoothing from the first display copy on
  // the window's options: Config's stretch and filter, with the 0.4.0 options set before (render.h set_presentation)
  Presentation p = presentation();
  p.stretch = c.stretch;
  p.filter = !c.linear_scaling ? ScaleFilter::Nearest : p.filter == ScaleFilter::Area ? ScaleFilter::Area
                                                                                     : ScaleFilter::Bilinear;
  set_presentation(p);
  return true;
}

void shutdown() {
  if (!g_backend) return;
  g_backend->overlay_shutdown();
  gx::flush();
  gx::destroy_all_textures();
  g_backend->shutdown();
  delete g_backend;
  g_backend = nullptr;
}

bool is_initialized() { return g_backend != nullptr; }

const char* backend_name() {
  if (!g_backend) return "";
  return g_backend_kind == BackendKind::OpenGL ? "OpenGL" : "Vulkan";
}

void present(bool black) {
  g_frame_pending = false;
  if (!g_backend) return;
  gx::flush();
  gx::StageScope scope(Stage::Present);
  g_backend->set_display_aspect(g_display_aspect.load());  // for a display copy made without an aspect
  g_backend->present(black);
}

// frame pacing (render.h, docs/FRAMERATE.md)
void commit(bool black) {
  g_frame_pending = false;
  if (!g_backend) return;
  gx::flush();
  gx::StageScope scope(Stage::Present);
  g_backend->set_display_aspect(g_display_aspect.load());
  g_backend->commit(black);
}

bool present_ready() { return !g_backend || g_backend->present_ready(); }

void present_latest() {
  if (!g_backend) return;
  gx::flush();
  gx::StageScope scope(Stage::Present);
  g_backend->set_display_aspect(g_display_aspect.load());
  g_backend->present(false);
}

bool frame_pending() { return g_frame_pending; }

bool read_last_frame_rgba(std::vector<uint8_t>& rgba, int& width, int& height) {
  if (!g_backend) return false;
  gx::flush();
  gx::StageScope scope(Stage::Readback);
  if (!g_backend->read_last_frame_rgba(rgba, width, height)) return false;
  // the display copy carries the EFB alpha; the picture on the screen has none (the movie module's picture leaves
  // alpha 0, which made its frame dumps look empty)
  for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
  return true;
}

bool read_efb_rgba(std::vector<uint8_t>& rgba, int& width, int& height) {
  if (!g_backend) return false;
  gx::flush();
  return g_backend->read_efb_rgba(rgba, width, height);
}

void on_window_resized() {
  if (g_backend) g_backend->on_window_resized();
}

void set_display_aspect(float aspect) {
  if (aspect > 0.0f && aspect < 100.0f) g_display_aspect.store(aspect);  // also rejects NaN
}

float display_aspect() { return g_display_aspect.load(); }

float last_frame_aspect() { return g_backend ? g_backend->shown_aspect() : g_display_aspect.load(); }

void set_internal_scale(int scale) {
  g_scale_request = scale;
  request_efb_size();
}

void set_wide_aspect(float aspect) {
  g_wide_aspect = aspect > 0.0f && aspect < 100.0f ? aspect : 0.0f;
  request_efb_size();
}

void set_vsync(bool on) {
  if (g_backend) g_backend->set_vsync(on);
}

int internal_scale_x100() { return g_backend ? g_backend->scale_x() * 100 : 100; }
int internal_scale_y_x100() { return g_backend ? g_backend->scale_y() * 100 : 100; }

// ---- 0.4.0 options (render.h): each packed into one atomic word, so any thread may set and read them --------------
namespace {

// Presentation: bit 0 stretch, bits 1-2 the filter, bits 3-9 sharpening (0..100), bits 10-16 brightness + 64
std::atomic<uint32_t> g_presentation{64u << 10};  // (the defaults: brightness 0)
uint32_t pack(const Presentation& p) {
  return (p.stretch ? 1u : 0u) | ((uint32_t)p.filter & 3u) << 1 | (uint32_t)std::clamp(p.sharpen_pct, 0, 100) << 3 |
         (uint32_t)(std::clamp(p.brightness, -50, 50) + 64) << 10;
}
Presentation unpack_presentation(uint32_t v) {
  Presentation p;
  p.stretch = (v & 1u) != 0;
  p.filter = (ScaleFilter)std::min<uint32_t>((v >> 1) & 3u, (uint32_t)ScaleFilter::Nearest);
  p.sharpen_pct = (int)((v >> 3) & 127u);
  p.brightness = (int)((v >> 10) & 127u) - 64;
  return p;
}

// TextureOptions: bits 0-1 the filter, bits 2-6 sharpness + 8, bits 7-11 the anisotropy count; a generation per change
std::atomic<uint32_t> g_texture_options{8u << 2};
std::atomic<uint32_t> g_texture_generation{0};
uint32_t pack(const TextureOptions& o) {
  const int a = o.aniso >= 16 ? 16 : o.aniso >= 8 ? 8 : o.aniso >= 4 ? 4 : o.aniso >= 2 ? 2 : o.aniso >= 1 ? 1 : 0;
  return std::min<uint32_t>((uint32_t)o.filter, (uint32_t)TexFilter::Nearest) |
         (uint32_t)(std::clamp(o.sharpness_q, -8, 8) + 8) << 2 | (uint32_t)a << 7;
}

std::atomic<int> g_shadow_mult{1};
std::atomic<int> g_console_colour{0};

}  // namespace

void set_presentation(const Presentation& p) {
  const uint32_t v = pack(p);
  g_presentation.store(v);
  // (the backend's own copy: written on the calling thread, as the window's options always were; it takes them at
  // its next present)
  if (g_backend) g_backend->set_presentation(unpack_presentation(v));
}

Presentation presentation() { return unpack_presentation(g_presentation.load()); }

bool read_window_rgba(int ww, int wh, std::vector<uint8_t>& rgba, int& width, int& height) {
  if (!g_backend || ww <= 0 || wh <= 0) return false;
  gx::flush();
  gx::StageScope scope(Stage::Readback);
  if (!g_backend->read_window_rgba(ww, wh, rgba, width, height)) return false;
  for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;  // (the window has no alpha)
  return true;
}

void set_texture_options(const TextureOptions& o) {
  const uint32_t v = pack(o);
  if (g_texture_options.exchange(v) != v) g_texture_generation.fetch_add(1);
}

TextureOptions texture_options() {
  const uint32_t v = g_texture_options.load();
  TextureOptions o;
  o.filter = (TexFilter)(v & 3u);
  o.sharpness_q = (int)((v >> 2) & 31u) - 8;
  o.aniso = (int)((v >> 7) & 31u);
  return o;
}

uint32_t texture_options_generation() { return g_texture_generation.load(); }

int max_anisotropy() { return g_backend ? std::max(1, g_backend->max_anisotropy()) : 1; }

int anisotropy_in_use() {
  const int forced = texture_options().aniso, most = max_anisotropy();
  return forced > 0 && most > 1 ? std::min(forced, most) : 0;
}

void set_shadow_quality(int mult) { g_shadow_mult.store(mult >= 4 ? 4 : mult >= 2 ? 2 : 1); }
int shadow_quality() { return g_shadow_mult.load(); }
bool take_shadow_redraw() { return g_backend && g_backend->take_pass_redraw(); }

void set_console_colour(int mode) { g_console_colour.store(mode == 1 ? 1 : 0); }
int console_colour() { return g_console_colour.load(std::memory_order_relaxed); }

namespace {
std::atomic<bool> g_copy_filter{true};
}
void set_copy_filter(bool as_game) { g_copy_filter.store(as_game); }
bool copy_filter() { return g_copy_filter.load(std::memory_order_relaxed); }

void set_edge_smoothing(int samples, bool sample_shading) {
  g_samples_request = samples == 2 || samples == 4 || samples == 8 ? samples : 1;
  g_shading_request = g_samples_request > 1 && sample_shading;
  // (the backend starts on the new mode's pipelines now, also when the EFB is made again only after the next display
  // copy: the in-game menu, which pauses the game in the middle of a frame, can then wait for them)
  if (g_backend) g_backend->prepare_samples(g_samples_request, g_shading_request);
  request_efb_size();
}

void set_post_smoothing(PostAA mode) {
  g_post_aa.store(mode);
  if (g_backend) g_backend->set_post_aa(mode);
}

PostAA post_smoothing_in_use() {
  const PostAA m = g_post_aa.load();
  return g_backend && !g_backend->post_aa_failed(m) ? m : PostAA::Off;
}

bool pipelines_pending() {
  if (!g_backend) return false;
  if (g_backend_kind == BackendKind::OpenGL) return gl_post_aa_pending(*g_backend);
  return g_backend->pipelines_pending();
}

bool wait_pipelines_ready(int ms) {
  if (!g_backend) return true;
  if (g_backend_kind == BackendKind::OpenGL) {
    gx::flush();  // (the programs are made between the GX front end's draws, as at a display copy)
    return gl_prepare_post_aa(*g_backend);
  }
  return g_backend->wait_pipelines_ready(ms);
}

int edge_samples() { return g_backend ? g_backend->samples() : 1; }
bool edge_sample_shading() { return g_backend && g_backend->samples() > 1 && g_backend->sample_shading(); }
PostAA post_smoothing() { return g_post_aa.load(); }

bool overlay_init() { return g_backend && g_backend->overlay_init(); }
void overlay_shutdown() {
  if (g_backend) g_backend->overlay_shutdown();
}
void overlay_new_frame() {
  if (g_backend) g_backend->overlay_new_frame();
}
void set_overlay(ImDrawData* draw_data) {
  if (g_backend) g_backend->set_overlay(draw_data);
}
void present_paused() {
  if (!g_backend) return;
  gx::flush();
  g_backend->present_paused();
}

bool render_overlay_rgba(ImDrawData* draw_data, std::vector<uint8_t>& rgba, int& width, int& height) {
  if (!g_backend || !draw_data) return false;
  gx::flush();
  gx::StageScope scope(Stage::Readback);
  return g_backend->render_overlay_rgba(draw_data, rgba, width, height);
}

DeviceInfo device_info() { return g_backend ? g_backend->device_info() : DeviceInfo{}; }

void request_thumbnail(int width, int height) {
  if (g_backend && width > 0 && height > 0) g_backend->request_thumbnail(width, height);
}

void set_indicator(uint32_t rgb) {
  if (g_backend) g_backend->set_indicator(rgb);
}

bool take_thumbnail(std::vector<uint8_t>& rgba, int& width, int& height) {
  if (!g_backend || !g_backend->take_thumbnail(rgba, width, height)) return false;
  for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;  // as read_last_frame_rgba: the screen has no alpha
  return true;
}

void set_interrupt_dispatcher(std::function<void(std::function<void()>)> dispatch) { g_dispatch = std::move(dispatch); }

const Stats& stats() { return g_stats; }
void reset_stats() { g_stats = Stats{}; }

#ifndef FZGX_HAVE_OPENGL
// this build has no OpenGL backend (src/render/gl/CMakeLists.txt: no OpenGL headers)
Backend* create_opengl_backend() { return nullptr; }
bool gl_post_aa_pending(Backend&) { return false; }
bool gl_prepare_post_aa(Backend&) { return true; }
#endif

Resources resources() {
  Resources r;
  gx::texture_resources(r);
  if (g_backend) g_backend->add_resources(r);
  return r;
}

}  // namespace fzgx::render
