// OpenGL backend: presents to the window (docs/RENDERER.md "OpenGL backend", "Presents").
//
// With vertical sync, SDL_GL_SwapWindow can wait - for the display, for the driver's queue of finished pictures, for
// the GPU to finish the picture (measured at a 60 Hz display: 3.0 ms a frame at fixed 60, 4.9 ms per interpolated
// picture, all of it on the game's thread; Vulkan's present never waits there: it queues the image,
// vkAcquireNextImageKHR waits only when every swapchain image is queued). So the swap runs on a thread of its own, the
// presenter, with a third context of the share group: the game's thread composes the window's picture (black bars, the
// display image letterboxed and flipped, the indicator square, the UI overlay) into one of three window-sized images,
// fences it and, at the end of the present, queues it (presenter_submit); the presenter waits for the fence on the
// GPU, blits the image into the window's back buffer and swaps (now 0.07 ms a frame on the game's thread). At most one
// picture waits in the queue while the presenter swaps the one before (Vulkan's FIFO with three images: one shown,
// one queued, one drawn): present_ready() is false while one waits (the frame pacer tries again later, as with
// Vulkan), and a present then waits until the presenter takes it (the vertical sync's rate limit of loops that present
// on their own, such as the in-game menu's). Without a window (headless) or when the presenter cannot start (no third
// context) the game's thread swaps itself, as before.
//
// The picture in the window (0.4.0; docs/RENDERER.md "The window's picture"): compose_window fits the display image
// into the window with glBlitFramebuffer while every presentation option the blit cannot do is at its default (smooth
// or sharp scaling, sharpening 0, brightness 0: the window's picture of before 0.4.0, call for call), else with the
// window passes of present.frag (as vulkan/vk_present.cpp): one pass (scaling, and the brightness) or, with sharpening,
// two (scaling into win_mid_, a texture of the picture's size, then sharpening and the brightness into the target),
// drawn through the context's copy framebuffer and empty vertex array (core GLSL 410: also the plain 4.1 path). The
// program is made on the game thread's context when a present first needs it. read_window_rgba composes the same
// picture into a texture of its own (development, tests; headless too).
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gl_internal.h"
#include "stall_marker.h"

namespace fzgx::render::gl {

namespace {
// GLSL 410 sources (src/render/gl/shaders), embedded at build time (embed_glsl.cmake)
const char kPostVert[] =
#include "gl_post_vert.inc"
    ;
const char kPresentFrag[] =
#include "gl_present_frag.inc"
    ;

// The presentation's options the blit cannot do: area scaling, sharpening, brightness.
bool needs_passes(const Presentation& p) {
  return p.filter == ScaleFilter::Area || p.sharpen_pct > 0 || p.brightness != 0;
}

// A program that ends through std::exit (fzgx --frames) does not shut the renderer down: the presenter thread is
// stopped by an atexit handler instead of being killed inside the driver at process exit (where the driver's own
// clean-up could then wait for a lock the killed thread held).
GlBackend* g_stop_at_exit = nullptr;
void stop_at_exit() {
  if (g_stop_at_exit) g_stop_at_exit->presenter_stop();
}
}  // namespace

// The presenter's context was made with the others (create_contexts); its thread starts at the end of init().
void GlBackend::presenter_start() {
  if (headless_ || !pres_ctx_ || pres_thread_.joinable()) return;
  if (std::getenv("FZGX_GL_NO_PRESENTER")) return;  // development: the game's thread swaps (the old way, measurements)
  pres_quit_ = false;
  pres_failed_ = false;
  pres_queued_ = PresentJob{};
  pres_showing_ = -1;
#if defined(__linux__)
  if (!home_window_ || !SDL_GL_MakeCurrent(home_window_, home_.ctx)) {
    std::fprintf(stderr, "render: OpenGL: no presenter thread (the main context keeps the game's window: %s)\n",
                 home_window_ ? SDL_GetError() : "no window of its own");
    return;
  }
#endif
  pres_thread_ = std::thread([this] { presenter_main(); });
  static const bool registered = std::atexit(&stop_at_exit) == 0;
  (void)registered;
  g_stop_at_exit = this;
  // wait until the thread has made its context current (or failed to): the presents know which way to go
  std::unique_lock<std::mutex> lk(pres_mu_);
  pres_cv_.wait(lk, [this] { return pres_running_ || pres_failed_; });
#if defined(__linux__)
  if (pres_failed_) SDL_GL_MakeCurrent(win_, home_.ctx);  // the game's thread swaps: its context takes the window back
#endif
}

void GlBackend::presenter_stop() {
  if (g_stop_at_exit == this) g_stop_at_exit = nullptr;
  if (!pres_thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> lk(pres_mu_);
    pres_quit_ = true;  // (a picture still queued is presented first)
  }
  pres_cv_.notify_all();
  pres_thread_.join();
  pres_running_ = false;
  if (pres_swaps_ && std::getenv("FZGX_GL_VERBOSE"))
    std::fprintf(stderr, "render: OpenGL: the presenter thread swapped %llu pictures, %.3f ms each (longest %.3f ms)\n",
                 (unsigned long long)pres_swaps_, (double)pres_swap_ns_ / 1e6 / (double)pres_swaps_,
                 (double)pres_swap_max_ns_ / 1e6);
}

// The presenter thread: its own context, one framebuffer object (the image it reads), the window's back buffer.
void GlBackend::presenter_main() {
  stall::name_this_thread("GL presenter");  // (the stall catcher names it so in its lines: stall_marker.h)
  const bool ok = SDL_GL_MakeCurrent(win_, pres_ctx_);
  GLuint fbo = 0;
  if (ok) {
    glGenFramebuffers(1, &fbo);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  }
  {
    std::lock_guard<std::mutex> lk(pres_mu_);
    pres_running_ = ok;
    pres_failed_ = !ok;
  }
  pres_cv_.notify_all();
  if (!ok) {
    std::fprintf(stderr, "render: OpenGL: no presenter thread (%s): the game's thread swaps the window's buffers\n",
                 SDL_GetError());
    return;
  }
  int interval = -1;
  std::unique_lock<std::mutex> lk(pres_mu_);
  for (;;) {
    pres_cv_.wait(lk, [this] { return pres_quit_ || pres_queued_.img >= 0; });
    if (pres_queued_.img < 0) break;  // quit, nothing left to show
    const PresentJob job = pres_queued_;
    pres_queued_ = PresentJob{};
    pres_showing_ = job.img;
    lk.unlock();
    pres_cv_.notify_all();                         // (a present waiting for room in the queue goes on)
    glWaitSync(job.ready, 0, GL_TIMEOUT_IGNORED);  // the picture is composed (on the GPU: no wait here)
    glDeleteSync(job.ready);
    if (job.interval != interval) {
      SDL_GL_SetSwapInterval(job.interval);
      interval = job.interval;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, job.tex, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, job.w, job.h, 0, 0, job.w, job.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    const auto t0 = std::chrono::steady_clock::now();
    {
      const stall::Block blocked("gl swap (SDL_GL_SwapWindow)");
      SDL_GL_SwapWindow(win_);
    }
    const uint64_t ns =
        (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
    const GLsync done = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);  // the image may be drawn again after this
    glFlush();
    lk.lock();
    pres_swaps_++;
    pres_swap_ns_ += ns;
    pres_swap_max_ns_ = std::max(pres_swap_max_ns_, ns);
    if (pres_done_[job.img]) glDeleteSync(pres_done_[job.img]);
    pres_done_[job.img] = done;
    pres_showing_ = -1;
    pres_cv_.notify_all();
  }
  lk.unlock();
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &fbo);
  glFinish();  // (the last swap's blit is done before the images go)
  SDL_GL_MakeCurrent(win_, nullptr);
}

// render.h present_ready: false while a picture waits for the presenter (it still swaps the one before: vertical sync).
bool GlBackend::present_ready() {
  if (headless_ || !pres_running_) return true;
  std::lock_guard<std::mutex> lk(pres_mu_);
  return pres_queued_.img < 0;
}

// The images go (shutdown; the presenter has stopped).
void GlBackend::presenter_free_images() {
  for (int i = 0; i < kPresentImages; i++) {
    if (pres_done_[i]) glDeleteSync(pres_done_[i]), pres_done_[i] = nullptr;
    free_tex(pres_img_[i]);
  }
  // the window passes' (0.4.0)
  free_tex(win_mid_);
  free_tex(win_read_);
  if (win_prog_) glDeleteProgram(win_prog_), win_prog_ = 0;
}

// The picture at its display aspect, letterboxed (or stretched) into the window with black bars, the indicator square
// and the UI overlay, then the buffer swap (by the presenter: the picture is composed into an image of the window's
// size, rows bottom-up as in the window, and queued). The display image's top row is its row 0; the window's row 0 is
// its bottom row, so the blit flips.
void GlBackend::present_to_window(const Tex* img) {
  int ww = 0, wh = 0;
  SDL_GetWindowSizeInPixels(win_, &ww, &wh);
  if (ww <= 0 || wh <= 0) return;  // minimised
  Ctx& c = *cur_;
  const int interval = cfg_.vsync ? 1 : 0;
  Tex* target = nullptr;  // the image composed (the presenter), or none: the window's back buffer (the game's thread)
  int k = -1;
  if (pres_running_) {
    GLsync reuse = nullptr;
    {
      // room in the queue: the presenter takes a queued picture at once unless it still swaps the one before (then this
      // waits, as Vulkan's acquire does when every image is queued; the frame pacer asks present_ready() first)
      const stall::Block blocked("gl presenter hand-off (waits until the presenter took the last picture)");
      std::unique_lock<std::mutex> lk(pres_mu_);
      pres_cv_.wait(lk, [this] { return pres_queued_.img < 0; });
      for (int i = 1; i <= kPresentImages; i++) {  // the next image in turn that the presenter does not read
        const int j = (pres_last_ + i) % kPresentImages;
        if (j != pres_showing_) {
          k = j;
          break;
        }
      }
      reuse = pres_done_[k];  // the presenter's blit of it the last time
      pres_done_[k] = nullptr;
    }
    if (reuse) {
      glWaitSync(reuse, 0, GL_TIMEOUT_IGNORED);
      glDeleteSync(reuse);
    }
    target = &pres_img_[k];
    if (!target->id || target->w != ww || target->h != wh) {
      free_tex(*target);
      *target = make_tex(ww, wh, 1, GL_RGBA8);
    }
  } else {
    if (c.swap_interval != interval) {
      SDL_GL_SetSwapInterval(interval);
      c.swap_interval = interval;
    }
  }
  compose_window(target ? target->id : 0, ww, wh, img, true);
  // the UI overlay (launcher, in-game menu) over the picture: only in the window, never in dumps or readbacks
  if (overlay_) draw_overlay(overlay_);
  // development: FZGX_GL_WINDOW_DUMP=<file.png> writes what each present puts into the window (the last one stays), for
  // checks of the window's picture with a hidden window (FZGX_HIDDEN_WINDOW=1); a name with "%d" (e.g. ui_%d.png):
  // only the presents with the UI overlay, numbered (the in-game menu over the paused game)
  static const char* const window_dump = std::getenv("FZGX_GL_WINDOW_DUMP");
  static const bool ui_only = window_dump && std::strstr(window_dump, "%d");
  static int ui_dumps = 0;
  if (window_dump && *window_dump && (!ui_only || (overlay_ && ui_ready_))) {
    char numbered[1024];
    if (ui_only) std::snprintf(numbered, sizeof numbered, window_dump, ui_dumps++);
    std::vector<uint8_t> px((size_t)ww * wh * 4), rows((size_t)ww * wh * 4);
    if (target) {
      bind_read_fbo(c.fbo_read);
      glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target->id, 0);
    } else {
      bind_read_fbo(0);
      glReadBuffer(GL_BACK);
    }
    glReadPixels(0, 0, ww, wh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < wh; y++)  // the window's rows are bottom-up
      std::memcpy(&rows[(size_t)y * ww * 4], &px[(size_t)(wh - 1 - y) * ww * 4], (size_t)ww * 4);
    for (size_t i = 3; i < rows.size(); i += 4) rows[i] = 255;
    write_png(ui_only ? numbered : window_dump, rows.data(), ww, wh);
  }
  if (!target) {
    const stall::Block blocked("gl swap (SDL_GL_SwapWindow)");
    SDL_GL_SwapWindow(win_);
    return;
  }
  const GLsync ready = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  glFlush();  // (the presenter's GPU wait needs the fence submitted)
  pres_pending_ = PresentJob{k, target->id, ready, interval, ww, wh};  // queued by presenter_submit
}

// The picture composed by present_to_window goes to the presenter: at the end of the present, after the frame's last
// GL calls of the game's thread (measured: a presenter starting right away made the frame-end fence's glFlush wait for
// its swap in the driver, 0.2-0.3 ms a frame).
void GlBackend::presenter_submit() {
  if (pres_pending_.img < 0) return;
  {
    std::lock_guard<std::mutex> lk(pres_mu_);
    pres_queued_ = pres_pending_;
    pres_last_ = pres_pending_.img;
  }
  pres_pending_ = PresentJob{};
  pres_cv_.notify_all();
}

// ---- the window's picture (0.4.0) -----------------------------------------------------------------------------------

bool GlBackend::make_window_program() {
  if (win_prog_) return true;
  if (win_failed_) return false;
  const auto t0 = std::chrono::steady_clock::now();
  const GLuint vs = compile(GL_VERTEX_SHADER, kPostVert, "", "post.vert (window picture)");
  const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, kPresentFrag, "", "present.frag") : 0;
  if (vs && fs) win_prog_ = link({vs, fs}, "present");
  if (vs) glDeleteShader(vs);  // (the program keeps what it needs)
  if (fs) glDeleteShader(fs);
  if (!win_prog_) {
    win_failed_ = true;
    std::fprintf(stderr, "render: OpenGL: the window picture's program could not be made (the window keeps smooth "
                         "scaling without sharpening and brightness)\n");
    return false;
  }
  static const char* const kNames[4] = {"pc.rect", "pc.size", "pc.params", "pc.info"};
  for (int i = 0; i < 4; i++) win_loc_[i] = glGetUniformLocation(win_prog_, kNames[i]);
  const GLint unit0 = 0;
  if (const GLint l = glGetUniformLocation(win_prog_, "src"); l >= 0) glProgramUniform1iv(win_prog_, l, 1, &unit0);
  std::fprintf(stderr, "render: OpenGL: window picture: its program made in %.1f ms\n",
               std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  return true;
}

void GlBackend::compose_window(GLuint target_tex, int ww, int wh, const Tex* img, bool square) {
  Ctx& c = *cur_;
  int dw = ww, dh = wh;
  if (img) {
    const float aspect = img->shown_at > 0.0f ? img->shown_at : display_aspect_;
    if (!cfg_.stretch) {
      if ((float)dw / (float)dh > aspect)
        dw = (int)((float)dh * aspect + 0.5f);
      else
        dh = (int)((float)dw / aspect + 0.5f);
    }
  }
  const int dx = (ww - dw) / 2, dy = (wh - dh) / 2;  // from the top left, as Vulkan
  // the window passes: when an option needs them and their program is there
  const Presentation p = presentation_;
  bool passes = img && needs_passes(p) && dw > 0 && dh > 0 && make_window_program();
  const bool sharpen = passes && p.sharpen_pct > 0;
  if (sharpen && (!win_mid_.id || win_mid_.w != dw || win_mid_.h != dh)) {
    free_tex(win_mid_);  // (GL keeps it until the commands issued before that read it are done)
    win_mid_ = make_tex(dw, dh, 1, GL_RGBA8);
    passes = win_mid_.id != 0;
  }
  const GLuint filter = p.filter == ScaleFilter::Area ? 1u : p.filter == ScaleFilter::Nearest ? 2u : 0u;
  const bool bright = p.brightness != 0;
  const float exponent = bright ? (float)(1.0 / std::pow(1.5, (double)p.brightness / 50.0)) : 1.0f;
  const float params[4] = {(float)p.sharpen_pct / 100.0f, exponent, 0.0f, 0.0f};
  // one full-picture pass from `src` (sampled bilinearly by the smooth filter) into the bound framebuffer's viewport
  const auto pass = [&](const Tex& src, const float rect[4], const float size[4], const GLuint info[4]) {
    use_program(win_prog_);
    glProgramUniform4fv(win_prog_, win_loc_[0], 1, rect);
    glProgramUniform4fv(win_prog_, win_loc_[1], 1, size);
    glProgramUniform4fv(win_prog_, win_loc_[2], 1, params);
    glProgramUniform4uiv(win_prog_, win_loc_[3], 1, info);
    bind_texture(0, src.id, linear_clamp_);
    bind_vao(c.vao_empty);
    glDrawArrays(GL_TRIANGLES, 0, 3);
  };
  if (passes && sharpen) {  // scaling into the intermediate texture (rows top-down, as Vulkan's), read 1:1 after
    bind_draw_fbo(c.fbo_draw);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, win_mid_.id, 0);
    no_raster_ops();
    set_color_mask(15);
    set_viewport(0.0f, 0.0f, (float)dw, (float)dh);
    const float rect[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    const float size[4] = {(float)dw, (float)dh, (float)img->w, (float)img->h};
    const GLuint info[4] = {0u, filter, 0u, 0u};
    pass(*img, rect, size, info);
  }
  if (target_tex) {
    bind_draw_fbo(c.fbo_draw);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target_tex, 0);
  } else {
    bind_draw_fbo(0);
  }
  no_raster_ops();
  set_color_mask(15);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  if (!img) return;
  if (passes) {
    // (the window's rows grow upwards: the picture's top edge is at wh - dy, and y runs downwards from there)
    set_viewport((float)dx, (float)(wh - dy - dh), (float)dw, (float)dh);
    const float rect[4] = {(float)dx, (float)(wh - dy), -1.0f, 0.0f};
    const Tex& src = sharpen ? win_mid_ : *img;
    const float size[4] = {(float)dw, (float)dh, (float)src.w, (float)src.h};
    const GLuint info[4] = {sharpen ? 1u : 0u, filter, bright ? 1u : 0u, 0u};
    pass(src, rect, size, info);
  } else {
    // the blit (before 0.4.0 the only way; with the defaults the window's picture is exactly this)
    bind_read_fbo(c.fbo_read);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, img->id, 0);
    glBlitFramebuffer(0, 0, img->w, img->h, dx, wh - dy, dx + dw, wh - dy - dh, GL_COLOR_BUFFER_BIT,
                      cfg_.linear_scaling ? GL_LINEAR : GL_NEAREST);
  }
  // diagnostics: the indicator square (set_indicator) in the picture's top right corner
  if (const uint32_t rgb = square ? indicator_.load() : 0; rgb != 0 && dw >= 64 && dh >= 64) {
    const int s = std::max(8, dh / 24);
    set_scissor(true, dx + dw - 2 * s, wh - (dy + 2 * s), s, s);
    glClearColor((float)((rgb >> 16) & 0xFF) / 255.0f, (float)((rgb >> 8) & 0xFF) / 255.0f,
                 (float)(rgb & 0xFF) / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    set_scissor(false, 0, 0, 0, 0);
  }
}

// render.h read_window_rgba: the picture of the last present composed for a window of ww x wh, as present_to_window
// composes it (no UI overlay, no indicator square), into win_read_ and read back (rows top-down).
bool GlBackend::read_window_rgba(int ww, int wh, std::vector<uint8_t>& rgba, int& w, int& h) {
  const Scope scope(this);
  if (!scope.ok() || ww <= 0 || wh <= 0) return false;
  flush_batch();
  const Tex* img = nullptr;
  if (!(presented_ && shown_black_) && have_display_) {
    auto it = displays_.find(presented_ && shown_ ? shown_ : last_display_);
    if (it != displays_.end()) img = &it->second;
  }
  if (!win_read_.id || win_read_.w != ww || win_read_.h != wh) {
    free_tex(win_read_);
    win_read_ = make_tex(ww, wh, 1, GL_RGBA8);
    if (!win_read_.id) return false;
  }
  compose_window(win_read_.id, ww, wh, img, false);
  std::vector<uint8_t> rows;
  if (!read_texture(win_read_, rows)) return false;
  rgba.resize(rows.size());
  for (int y = 0; y < wh; y++)  // (the window's rows are bottom-up)
    std::memcpy(&rgba[(size_t)y * ww * 4], &rows[(size_t)(wh - 1 - y) * ww * 4], (size_t)ww * 4);
  w = ww;
  h = wh;
  return true;
}

}  // namespace fzgx::render::gl
