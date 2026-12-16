// Frame interpolation support of the OpenGL backend (docs/FRAMERATE.md, backend.h): the second EFB for the replayed
// pictures (set_replay_target: the game's EFB keeps the picture it is drawing) and the static buffers that hold a
// recorded picture's vertices and indices for its replays. commit() (present without the buffer swap) is in
// gl_device.cpp, present_ready() (false while a picture waits for the presenter thread) in gl_present.cpp.
#include <cstdio>
#include <utility>

#include "gl_internal.h"

namespace fzgx::render::gl {

// While on, draws, clears, copies and peeks use a second EFB of the same size (the texture pairs are swapped, as the
// Vulkan backend swaps its images; each context keeps a framebuffer object for each, efb_fbo), and present() shows the
// display copies made meanwhile; off restores the game's EFB and the display image the next present() shows.
bool GlBackend::set_replay_target(bool on) {
  const Scope scope(this);
  if (!scope.ok()) return false;
  if (on == replay_) return true;
  flush_batch();
  std::swap(efb_color_, efb_alt_color_);
  std::swap(efb_depth_, efb_alt_depth_);
  std::swap(efb_ms_, efb_alt_ms_);  // (edge smoothing's multisampled renderbuffers, gl_msaa.cpp)
  const int ms_want = samples_ > 1 ? samples_ : 0;
  if (on && (!efb_color_.id || efb_color_.w != efb_alt_color_.w || efb_color_.h != efb_alt_color_.h ||
             efb_ms_.samples != ms_want)) {
    free_tex(efb_color_);  // made before a change of the internal resolution or edge smoothing (or not yet)
    free_tex(efb_depth_);
    free_ms(efb_ms_);
    if (!create_efb()) {
      free_tex(efb_color_);
      free_tex(efb_depth_);
      free_ms(efb_ms_);
      std::swap(efb_color_, efb_alt_color_);
      std::swap(efb_depth_, efb_alt_depth_);
      std::swap(efb_ms_, efb_alt_ms_);
      return false;
    }
  }
  if (on) {
    replay_saved_display_ = last_display_;
  } else {
    last_display_ = replay_saved_display_;  // the next present() shows the game's picture again
  }
  replay_ = on;
  efb_gen_++;  // EFB peeks read the game's EFB again
  return true;
}

// The second EFB goes (its textures and edge smoothing's renderbuffers; the next set_replay_target(true) makes it
// again): when the frame interpolation is switched off (backend.h drop_replay_target: render::set_interpolation(false),
// called by the frame pacer on the thread that runs the game's renderer calls when the frame rate goes back to the
// fixed 60) and when the EFB changes size or edge smoothing (set_scale: it no longer fits). Else it stayed for the rest
// of the session in fixed-60 mode: up to about 370 MB with supersampling 8x at a 3840x1344 EFB. Never during a replay
// (efb_alt_* is the game's EFB then).
void GlBackend::drop_replay_target() {
  const Scope scope(this);
  if (!scope.ok() || replay_) return;
  flush_batch();  // (the plain 4.1 path's pending draws first; none of them draws into the second EFB outside a replay)
  free_tex(efb_alt_color_);  // (free_tex lets the framebuffer objects that hold it go: forget_efb)
  free_tex(efb_alt_depth_);
  free_ms(efb_alt_ms_);
}

// ---- static buffers (backend.h create_static_buffer): a recorded picture's vertices and indices -----------------

// A GL_STATIC_DRAW buffer, mapped for the CPU's writes at once (a fresh buffer: nothing to wait for); unmapping it
// (finish_static_buffer) lets the driver move it to video memory, where the replays' vertex fetches read it.
BufId GlBackend::create_static_buffer(size_t bytes) {
  const Scope scope(this);
  if (!scope.ok() || bytes == 0) return 0;
  StaticBuf b;
  b.bytes = bytes;
  glGenBuffers(1, &b.buf);
  glBindBuffer(GL_COPY_WRITE_BUFFER, b.buf);
  glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)bytes, nullptr, GL_STATIC_DRAW);
  b.map = glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
  if (!b.map) {
    glDeleteBuffers(1, &b.buf);
    return 0;  // the draws copy their data as usual
  }
  buf_bytes_ += bytes;
  BufId id;
  if (!free_statics_.empty()) {
    id = free_statics_.back();
    free_statics_.pop_back();
    statics_[id - 1] = b;
  } else {
    statics_.push_back(b);
    id = (BufId)statics_.size();
  }
  return id;
}

void* GlBackend::map_static_buffer(BufId id) { return id && id <= statics_.size() ? statics_[id - 1].map : nullptr; }

void GlBackend::finish_static_buffer(BufId id) {
  if (!id || id > statics_.size() || !statics_[id - 1].map) return;
  const Scope scope(this);
  if (!scope.ok()) return;
  StaticBuf& b = statics_[id - 1];
  glBindBuffer(GL_COPY_WRITE_BUFFER, b.buf);
  const GLboolean intact = glUnmapBuffer(GL_COPY_WRITE_BUFFER);
  b.map = nullptr;
  b.ready = intact == GL_TRUE;  // (GL_FALSE: the contents were lost meanwhile; the draws copy their data instead)
}

// Deleted at once: GL keeps the buffer until the draws submitted before have finished with it.
void GlBackend::destroy_static_buffer(BufId id) {
  if (!id || id > statics_.size() || !statics_[id - 1].buf) return;
  const Scope scope(this);
  StaticBuf& b = statics_[id - 1];
  if (scope.ok()) {
    if (!batch_.empty()) flush_batch();  // (pending draws may read it)
    if (b.map) {
      glBindBuffer(GL_COPY_WRITE_BUFFER, b.buf);
      glUnmapBuffer(GL_COPY_WRITE_BUFFER);
    }
    glDeleteBuffers(1, &b.buf);
  }
  for (Ctx* c : {&home_, &other_})  // (a reused name must not look like the buffer a static VAO points at)
    if (c->vao_static_buf == b.buf) c->vao_static_buf = 0;
  buf_bytes_ -= b.bytes;
  b = StaticBuf{};
  free_statics_.push_back(id);
}

// vao_static bound with its attributes and indices in `buf` (set again only when another buffer is drawn from: the
// draws of a replay all read the same one).
void GlBackend::bind_static_vao(Ctx& c, GLuint buf) {
  bind_vao(c.vao_static);
  if (c.vao_static_buf == buf) return;
  glBindBuffer(GL_ARRAY_BUFFER, buf);
  point_attributes();
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf);
  c.vao_static_buf = buf;
}

}  // namespace fzgx::render::gl
