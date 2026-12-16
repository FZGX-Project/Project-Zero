// OpenGL backend: post-process smoothing of the display copies (render.h PostAA; docs/RENDERER.md "Post-process
// smoothing (FXAA, SMAA)"), as the Vulkan backend's vulkan/vk_postaa.cpp. With a mode on, copy_to_display makes its
// copy into post_src_ (a texture of the display copy's size) and post_aa_run draws the smoothed picture from there into
// the display image, so the window, frame dumps, readbacks, thumbnails and the in-game menu's paused picture all show
// it. With it off nothing here runs.
//
// FXAA: one pass (post.vert + fxaa.frag). SMAA 1x: three passes (smaa.vert + smaa.frag, SMAA_PASS 0 / 1 / 2): luma
// edges into post_edges_ (RG8, cleared to 0 first: the pass discards pixels without an edge), blending weights into
// post_blend_ (RGBA8, every pixel written), neighbourhood blending into the display image. The programs (shared by the
// contexts), SMAA's area and search textures and the textures of the passes are made at the first display copy that
// needs them (not per frame), or before it when the in-game menu closes after a change (render.h wait_pipelines_ready:
// gl_prepare_post_aa below; a GL program is made on a GL context, so not on a worker thread as Vulkan's pipelines);
// the pass textures are made again when the display copy changes size. The passes draw through the context's own copy
// framebuffer and empty vertex array (Ctx::fbo_draw, vao_empty) and the state cache. When the programs cannot be made
// both modes stay off (post_failed_); when SMAA's textures cannot be made only SMAA does
// (Backend::mark_post_aa_failed).
#include <chrono>
#include <cstdio>
#include <cstdlib>

#include "gl_internal.h"

// SMAA's precomputed area (160x560 RG8) and search (64x16 R8) textures (third_party/smaa/Textures, unchanged data)
#include "Textures/AreaTex.h"
#include "Textures/SearchTex.h"

namespace fzgx::render::gl {

namespace {

// GLSL 410 sources (src/render/gl/shaders), embedded at build time with their #include expanded (embed_glsl.cmake)
const char kPostVert[] =
#include "gl_post_vert.inc"
    ;
const char kFxaaFrag[] =
#include "gl_fxaa_frag.inc"
    ;
const char kSmaaVert[] =
#include "gl_smaa_vert.inc"
    ;
const char kSmaaFrag[] =
#include "gl_smaa_frag.inc"
    ;

// The programs (GlBackend::post_progs_): FXAA, then SMAA's three passes.
enum : int { kFxaa, kSmaaEdges, kSmaaWeights, kSmaaBlend };

// Development (tests): FZGX_FORCE_SMAA_FAIL=1 - SMAA's textures "cannot be made" (as on a GPU without the memory for
// them), so that SMAA is reported unavailable while FXAA keeps working.
bool force_smaa_fail() {
  const char* e = std::getenv("FZGX_FORCE_SMAA_FAIL");
  return e && e[0] && e[0] != '0';
}

// What `mode` needs, made once on the current context: the four programs (link() counts them as the game thread's
// pipelines, render.h Timing; logged) and for SMAA its two textures. False: the mode cannot run (reported once).
bool make_mode_ready(GlBackend& b, PostAA mode) {
  if (mode == PostAA::Off || b.post_failed_ || b.post_aa_failed(mode)) return false;
  if (!b.post_progs_[0]) {
    const auto t0 = std::chrono::steady_clock::now();
    if (!b.make_post_programs()) {
      std::fprintf(stderr,
                   "render: OpenGL: post-process smoothing is not available (its programs could not be made)\n");
      b.post_failed_ = true;
      b.mark_post_aa_failed(PostAA::FXAA);
      b.mark_post_aa_failed(PostAA::SMAA);
      return false;
    }
    std::fprintf(stderr, "render: OpenGL: post-process smoothing: 4 programs made in %.1f ms\n",
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  if (mode == PostAA::SMAA && !b.smaa_area_.id && !b.make_smaa_textures()) {
    std::fprintf(stderr, "render: OpenGL: SMAA is not available (its textures could not be made)\n");
    b.mark_post_aa_failed(PostAA::SMAA);  // (FXAA still works)
    return false;
  }
  return true;
}

// The mode set still needs something make_mode_ready makes.
bool mode_pending(const GlBackend& b) {
  const PostAA m = (PostAA)b.post_request_.load(std::memory_order_relaxed);
  if (m == PostAA::Off || b.post_failed_ || b.post_aa_failed(m)) return false;
  return !b.post_progs_[0] || (m == PostAA::SMAA && !b.smaa_area_.id);
}

}  // namespace

bool GlBackend::post_aa_prepare(int w, int h) {
  if (!make_mode_ready(*this, post_mode_)) return false;
  const bool smaa = post_mode_ == PostAA::SMAA;
  const auto fit = [&](Tex& t, GLenum format) {
    if (t.id && t.w == w && t.h == h) return true;
    free_tex(t);  // (GL keeps it until the commands issued before that read it are done)
    t = make_tex(w, h, 1, format);
    return t.id != 0;
  };
  if (!fit(post_src_, GL_RGBA8)) return false;
  if (smaa && (!fit(post_edges_, GL_RG8) || !fit(post_blend_, GL_RGBA8))) return false;
  return true;
}

Tex* GlBackend::post_aa_source(int w, int h) {
  post_mode_ = (PostAA)post_request_.load(std::memory_order_relaxed);
  // the textures of a mode no longer in use go back (the programs and SMAA's two small textures stay)
  if (post_mode_ != PostAA::SMAA) free_tex(post_edges_), free_tex(post_blend_);
  if (post_mode_ == PostAA::Off) {
    free_tex(post_src_);
    return nullptr;
  }
  return post_aa_prepare(w, h) ? &post_src_ : nullptr;
}

bool GlBackend::make_post_programs() {
  struct Desc {
    const char* vs;
    const char* fs;
    const char* defines;
    const char* name;
    const char* samplers[3];  // bound to texture units 0, 1, 2
  };
  static const Desc kDesc[4] = {
      {kPostVert, kFxaaFrag, "", "fxaa", {"src", nullptr, nullptr}},
      {kSmaaVert, kSmaaFrag, "#define SMAA_PASS 0\n", "smaa (edges)", {"color_tex", nullptr, nullptr}},
      {kSmaaVert, kSmaaFrag, "#define SMAA_PASS 1\n", "smaa (weights)", {"edges_tex", "area_tex", "search_tex"}},
      {kSmaaVert, kSmaaFrag, "#define SMAA_PASS 2\n", "smaa (blending)", {"color_tex", "blend_tex", nullptr}},
  };
  for (int i = 0; i < 4; i++) {
    const Desc& d = kDesc[i];
    const GLuint vs = compile(GL_VERTEX_SHADER, d.vs, d.defines, d.name);
    const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, d.fs, d.defines, d.name) : 0;
    if (vs && fs) post_progs_[i] = link({vs, fs}, d.name);
    if (vs) glDeleteShader(vs);  // (the program keeps what it needs)
    if (fs) glDeleteShader(fs);
    if (!post_progs_[i]) return false;
    post_loc_metrics_[i] = glGetUniformLocation(post_progs_[i], "u_metrics");
    for (GLint unit = 0; unit < 3; unit++)
      if (d.samplers[unit])
        if (const GLint l = glGetUniformLocation(post_progs_[i], d.samplers[unit]); l >= 0)
          glProgramUniform1iv(post_progs_[i], l, 1, &unit);
  }
  return true;
}

// SMAA's area and search textures, uploaded once.
bool GlBackend::make_smaa_textures() {
  if (force_smaa_fail()) return false;  // (development: FZGX_FORCE_SMAA_FAIL)
  smaa_area_ = make_tex(AREATEX_WIDTH, AREATEX_HEIGHT, 1, GL_RG8);
  smaa_search_ = make_tex(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, GL_R8);
  if (!smaa_area_.id || !smaa_search_.id) return false;
  // (rows of 320 and 64 bytes: the unpack alignment of 4 reads them whole)
  bind_for_edit(smaa_area_.id);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, AREATEX_WIDTH, AREATEX_HEIGHT, GL_RG, GL_UNSIGNED_BYTE, areaTexBytes);
  bind_for_edit(smaa_search_.id);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, GL_RED, GL_UNSIGNED_BYTE, searchTexBytes);
  return true;
}

// One full-target pass: program `p` draws into `dst` from the textures `src` (units 0, 1, 2; null: none). `clear`: the
// target starts as 0 (SMAA's edges), else every pixel is written.
void GlBackend::post_pass(int p, Tex& dst, const Tex* const src[3], bool clear) {
  Ctx& x = *cur_;
  bind_draw_fbo(x.fbo_draw);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst.id, 0);
  no_raster_ops();
  set_color_mask(15);
  set_viewport(0.0f, 0.0f, (float)dst.w, (float)dst.h);
  if (clear) {
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  use_program(post_progs_[p]);
  const float metrics[4] = {1.0f / (float)dst.w, 1.0f / (float)dst.h, (float)dst.w, (float)dst.h};
  glProgramUniform4fv(post_progs_[p], post_loc_metrics_[p], 1, metrics);
  for (int i = 0; i < 3; i++)
    if (src[i]) bind_texture(i, src[i]->id, linear_clamp_);
  bind_vao(x.vao_empty);
  glDrawArrays(GL_TRIANGLES, 0, 3);
}

void GlBackend::post_aa_run(Tex& dst) {
  if (post_mode_ == PostAA::FXAA) {
    const Tex* const src[3] = {&post_src_, nullptr, nullptr};
    post_pass(kFxaa, dst, src, false);
  } else {
    const Tex* const edges_src[3] = {&post_src_, nullptr, nullptr};
    post_pass(kSmaaEdges, post_edges_, edges_src, true);
    const Tex* const weights_src[3] = {&post_edges_, &smaa_area_, &smaa_search_};
    post_pass(kSmaaWeights, post_blend_, weights_src, false);
    const Tex* const blend_src[3] = {&post_src_, &post_blend_, nullptr};
    post_pass(kSmaaBlend, dst, blend_src, false);
  }
}

void GlBackend::destroy_post_aa() {
  for (Tex* t : {&post_src_, &post_edges_, &post_blend_, &smaa_area_, &smaa_search_}) free_tex(*t);
  for (GLuint& p : post_progs_)
    if (p) glDeleteProgram(p), p = 0;
}

}  // namespace fzgx::render::gl

namespace fzgx::render {

// backend.h: the in-game menu makes the mode's programs (and SMAA's textures) before the game goes on (render.h
// wait_pipelines_ready), on the game thread's context, instead of the race's first display copy doing it.
bool gl_post_aa_pending(Backend& backend) { return gl::mode_pending(static_cast<gl::GlBackend&>(backend)); }

bool gl_prepare_post_aa(Backend& backend) {
  auto& b = static_cast<gl::GlBackend&>(backend);
  if (!gl::mode_pending(b)) return true;
  const gl::GlBackend::Scope scope(&b);
  if (!scope.ok()) return false;
  b.flush_batch();  // (the plain 4.1 path's pending draws first, as at a display copy: the state cache changes here)
  gl::make_mode_ready(b, (PostAA)b.post_request_.load(std::memory_order_relaxed));  // (a failure is reported there)
  return !gl::mode_pending(b);
}

}  // namespace fzgx::render
