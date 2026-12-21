// OpenGL backend: edge smoothing - MSAA and supersampling of the EFB (docs/RENDERER.md "Edge smoothing"), as the
// Vulkan backend's vk_msaa.cpp.
//
// With 2, 4 or 8 samples the EFB's framebuffer objects (efb_fbo) have multisampled renderbuffers (RGBA8, 32-bit float
// depth) in place of the EFB's textures, so draws and clears go there. The textures stay what everything that reads
// the EFB reads - copies (run_copy samples them), peeks (snapshot_efb), read_efb_rgba - and receive the resolve of the
// renderbuffers right before such a read: glBlitFramebuffer from the multisampled framebuffer to resolve_fbo (colour:
// the average of the samples; depth with GL_NEAREST: the driver picks one sample of the pixel, OpenGL leaves it open
// which - the Vulkan backend takes sample 0). The blit covers only the part the reader needs and is skipped when no
// draw or clear came since a resolve of that part (efb_resolve.h ResolvedArea, one for colour and one for depth). Depth
// is blitted only for the readers of depth (copies of a Z format, peeks), as in vk_msaa.cpp: the game's copies are
// nearly all of colour. Renderbuffers keep their contents like textures, across frames and copies.
//
// Supersampling: GL_SAMPLE_SHADING with glMinSampleShading(1), core since OpenGL 4.0 (so also on the plain 4.1 path).
// GL_MULTISAMPLE and GL_SAMPLE_SHADING are switched on for the EFB's draws only (issue_draw); without edge smoothing
// nothing of this is called. The sample count is clamped to GL_MAX_SAMPLES; a driver that refuses the framebuffer
// (incomplete) gets half the samples, down to none.
//
// A few edge pixels vary: where an alpha-blended triangle covers only some samples of a pixel, the GPU's blended
// result of those samples can differ by a level from run to run under OpenGL (timing decides; seen on one
// driver, not on Vulkan), so two identical runs with edge smoothing can differ in a few edge pixels. Not the order of
// this backend's calls (docs/RENDERER.md "OpenGL: a few edge pixels vary" lists what was ruled out); the tests allow
// it. Development: FZGX_GL_EDGE_ALIASED_BLENDS=1 rasterises blended draws without multisampling (issue_draw), which
// makes the runs identical to the bit.
#include <algorithm>
#include <cstdio>

#include "gl_internal.h"

namespace fzgx::render::gl {

int GlBackend::supported_samples(int samples) const {
  int n = 1;
  while (n * 2 <= std::min(samples, 8) && n * 2 <= max_samples_) n *= 2;
  return n;
}

bool GlBackend::set_samples(int samples, bool sample_shading) {
  const int want = samples == 2 || samples == 4 || samples == 8 ? samples : 1;
  const int n = supported_samples(want);
  // said once per request (render.cpp gives the same request again at every remake of the EFB; a new one says it, also
  // when the limit makes it the same as the one before)
  const bool new_request = want != asked_samples_ || sample_shading != asked_shading_;
  asked_samples_ = want;
  asked_shading_ = sample_shading;
  if (new_request && n != want)
    std::printf("render: edge smoothing: %d samples asked for, OpenGL offers %d (GL_MAX_SAMPLES)\n", want, n);
  samples_req_ = n;
  shading_req_ = n > 1 && sample_shading;
  return samples_req_ != samples_ || shading_req_ != sample_shading_;
}

void GlBackend::free_ms(MsBuffers& m) {
  if (m.color) glDeleteRenderbuffers(1, &m.color);
  if (m.depth) glDeleteRenderbuffers(1, &m.depth);
  tex_bytes_ -= m.bytes;
  m = MsBuffers{};
}

// The renderbuffers of the EFB (samples_ > 1), attached by efb_fbo. A count the driver refuses (the framebuffer is not
// complete) is halved until it accepts one; none at all: false (set_scale goes on without edge smoothing).
bool GlBackend::create_efb_ms() {
  free_ms(efb_ms_);
  resolved_.forget();
  resolved_depth_.forget();
  for (int n = samples_; n > 1; n /= 2) {
    MsBuffers m;
    m.samples = n;
    glGenRenderbuffers(1, &m.color);
    glGenRenderbuffers(1, &m.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, m.color);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, GL_RGBA8, efb_color_.w, efb_color_.h);
    glBindRenderbuffer(GL_RENDERBUFFER, m.depth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, GL_DEPTH_COMPONENT32F, efb_color_.w, efb_color_.h);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    m.bytes = (uint64_t)efb_color_.w * efb_color_.h * 8 * n;
    tex_bytes_ += m.bytes;
    // complete? (checked on the context's resolve framebuffer object, which is attached again before every use)
    Ctx& c = *cur_;
    bind_draw_fbo(c.fbo_resolve);
    c.resolve_serial = 0;
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m.color);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m.depth);
    const GLenum status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, 0);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
    if (status == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR) {
      efb_ms_ = m;
      if (n != samples_) {
        std::printf("render: edge smoothing: the driver refused %d samples, %d are used\n", samples_, n);
        samples_ = samples_req_ = n;
      }
      return true;
    }
    free_ms(m);
  }
  if (samples_ > 1) {
    std::fprintf(stderr, "render: edge smoothing: the driver refused a multisampled EFB\n");
    return false;
  }
  return true;
}

bool GlBackend::create_efb_or_off() {
  if (create_efb()) return true;
  if (samples_ == 1) return false;
  // the multisampled renderbuffers could not be made (video memory, or refused by the driver): no edge smoothing
  std::fprintf(stderr, "render: edge smoothing (%d samples) is off: its EFB could not be made\n", samples_);
  destroy_efb();
  samples_ = samples_req_ = 1;
  sample_shading_ = shading_req_ = false;
  return create_efb();
}

GLuint GlBackend::resolve_fbo(Ctx& c) {
  if (c.resolve_serial != efb_color_.serial) {
    bind_draw_fbo(c.fbo_resolve);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, efb_color_.id, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, efb_depth_.id, 0);
    c.resolve_serial = efb_color_.serial;
  }
  return c.fbo_resolve;
}

void GlBackend::resolve_efb(const EfbRect& want, bool depth) {
  if (!efb_ms_.color) return;
  const EfbRect r{std::clamp(want.x0, 0, efb_color_.w), std::clamp(want.y0, 0, efb_color_.h),
                  std::clamp(want.x1, 0, efb_color_.w), std::clamp(want.y1, 0, efb_color_.h)};
  if (r.empty()) return;
  const bool color = !resolved_.covers(efb_gen_, r);
  depth = depth && !resolved_depth_.covers(efb_gen_, r);
  if (!color && !depth) return;
  flush_batch();
  Ctx& c = *cur_;
  const GLuint src = efb_fbo(c), dst = resolve_fbo(c);
  bind_read_fbo(src);
  bind_draw_fbo(dst);
  set_scissor(false, 0, 0, 0, 0);  // (the scissor test applies to blits; write masks do not)
  // rows as stored: row 0 is the EFB's top row in both (gl_internal.h)
  glBlitFramebuffer(r.x0, r.y0, r.x1, r.y1, r.x0, r.y0, r.x1, r.y1,
                    (color ? GL_COLOR_BUFFER_BIT : 0u) | (depth ? GL_DEPTH_BUFFER_BIT : 0u), GL_NEAREST);
  if (color) resolved_.add(efb_gen_, r);
  if (depth) resolved_depth_.add(efb_gen_, r);
  timing_mut().efb_resolves++;
}

}  // namespace fzgx::render::gl
