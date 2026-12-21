// OpenGL backend: programs, samplers, textures, streaming buffers, draws, EFB clears and copies, the state cache.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

#include "dolphin/gx.h"
#include "stall_marker.h"
#include "gl_internal.h"

#ifndef GL_TEXTURE_MAX_ANISOTROPY
#define GL_TEXTURE_MAX_ANISOTROPY 0x84FE
#endif

namespace fzgx::render::gl {

namespace {

// GLSL 410 sources (src/render/gl/shaders), embedded at build time (embed_glsl.cmake)
const char kGxVert[] =
#include "gl_gx_vert.inc"
    ;
const char kGxFrag[] =
#if defined(__linux__) || defined(__APPLE__)
#include "gl_gx_linux_frag.inc"  // (gx_linux.frag: the TEV inputs without arrays, its first lines say why)
#else
#include "gl_gx_frag.inc"
#endif
    ;
const char kGxLineGeom[] =
#include "gl_gx_line_geom.inc"
    ;
const char kCopyVert[] =
#include "gl_copy_vert.inc"
    ;
const char kCopyFrag[] =
#include "gl_copy_frag.inc"
    ;

constexpr size_t kNone = ~size_t(0);
constexpr GLuint kUnknown = 0xFFFFFFFFu;  // state cache: binding not known (forces the next bind)

size_t align_up(size_t v, size_t a) { return (v + a - 1) / a * a; }

// GXBlendFactor -> GL (the same tables as the Vulkan backend's)
GLenum src_factor(uint32_t v) {
  static const GLenum t[8] = {GL_ZERO,      GL_ONE,
                              GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                              GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
                              GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA};
  return t[v & 7];
}

GLenum dst_factor(uint32_t v) {
  static const GLenum t[8] = {GL_ZERO,      GL_ONE,
                              GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR,
                              GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
                              GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA};
  return t[v & 7];
}

}  // namespace

// ---- programs -----------------------------------------------------------------------------------------------------

// Compiles `source` with `defines` (lines "#define X\n") inserted after its #version line.
GLuint GlBackend::compile(GLenum stage, const char* source, const char* defines, const char* name) {
  std::string s = source;
  const size_t v = s.find("#version");
  const size_t eol = v == std::string::npos ? std::string::npos : s.find('\n', v);
  if (eol != std::string::npos && defines && *defines) s.insert(eol + 1, defines);
  const GLuint sh = glCreateShader(stage);
  const char* p = s.c_str();
  glShaderSource(sh, 1, &p, nullptr);
  glCompileShader(sh);
  GLint ok = 0;
  glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[4096];
    GLsizei n = 0;
    glGetShaderInfoLog(sh, sizeof log, &n, log);
    std::fprintf(stderr, "render: OpenGL: shader %s does not compile:\n%.*s\n", name, (int)n, log);
    glDeleteShader(sh);
    return 0;
  }
  return sh;
}

GLuint GlBackend::link(std::initializer_list<GLuint> shaders, const char* name) {
  const auto t0 = std::chrono::steady_clock::now();
  const GLuint p = glCreateProgram();
  for (GLuint s : shaders) glAttachShader(p, s);
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[4096];
    GLsizei n = 0;
    glGetProgramInfoLog(p, sizeof log, &n, log);
    std::fprintf(stderr, "render: OpenGL: program %s does not link:\n%.*s\n", name, (int)n, log);
    glDeleteProgram(p);
    return 0;
  }
  Timing& tm = timing_mut();  // (counted as "pipelines": one program per shader variant)
  tm.pipelines++;
  tm.pipeline_ns +=
      (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
  return p;
}

bool GlBackend::create_programs() {
  vs_ = compile(GL_VERTEX_SHADER, kGxVert, clip_control_ ? "#define FZGX_CLIP_ZERO_ONE\n" : "", "gx.vert");
  fs_ = compile(GL_FRAGMENT_SHADER, kGxFrag, "", "gx.frag");
  fs_ztex_ = compile(GL_FRAGMENT_SHADER, kGxFrag, "#define ZTEX\n", "gx.frag (ZTEX)");
  fs_dual_ = compile(GL_FRAGMENT_SHADER, kGxFrag, "#define DUAL_SRC\n", "gx.frag (DUAL_SRC)");
  fs_ztex_dual_ = compile(GL_FRAGMENT_SHADER, kGxFrag, "#define ZTEX\n#define DUAL_SRC\n", "gx.frag (ZTEX, DUAL_SRC)");
  gs_line_ =
      compile(GL_GEOMETRY_SHADER, kGxLineGeom, clip_control_ ? "#define FZGX_CLIP_ZERO_ONE\n" : "", "gx_line.geom");
  copy_vs_ = compile(GL_VERTEX_SHADER, kCopyVert, "", "copy.vert");
  copy_fs_ = compile(GL_FRAGMENT_SHADER, kCopyFrag, "", "copy.frag");
  if (!vs_ || !fs_ || !fs_ztex_ || !fs_dual_ || !fs_ztex_dual_ || !gs_line_ || !copy_vs_ || !copy_fs_) return false;
#ifdef __APPLE__
  // "discard" defined as nothing: the alpha test drops no pixel
  static const char* const kKeepsAll[2][2] = {
      {"#define discard\n", "#define discard\n#define ZTEX\n"},
      {"#define discard\n#define DUAL_SRC\n", "#define discard\n#define ZTEX\n#define DUAL_SRC\n"}};
  for (int d = 0; d < 2; d++)
    for (int z = 0; z < 2; z++)
      if (!(fs_keeps_all_[d][z] = compile(GL_FRAGMENT_SHADER, kGxFrag, kKeepsAll[d][z], "gx.frag (no discard)")))
        return false;
  for (int v = 0; v < 16; v++)
    if (!gx_program((v & 1) != 0, (v & 2) != 0, (v & 4) != 0, (v & 8) != 0)) return false;
#else
  for (int d = 0; d < 2; d++)
    for (int z = 0; z < 2; z++)
      for (int l = 0; l < 2; l++)
        if (!gx_program(z != 0, l != 0, d != 0)) return false;
#endif
  copy_prog_ = link({copy_vs_, copy_fs_}, "copy");
  if (!copy_prog_) return false;
  static const char* const kCopyNames[4] = {"pc.src", "pc.inv", "pc.vf", "pc.info"};
  for (int i = 0; i < 4; i++) copy_loc_[i] = glGetUniformLocation(copy_prog_, kCopyNames[i]);
  const GLint unit0 = 0, unit1 = 1;
  if (const GLint l = glGetUniformLocation(copy_prog_, "efb_color"); l >= 0)
    glProgramUniform1iv(copy_prog_, l, 1, &unit0);
  if (const GLint l = glGetUniformLocation(copy_prog_, "efb_depth"); l >= 0)
    glProgramUniform1iv(copy_prog_, l, 1, &unit1);
  // the copies' samplers: EFB colour filtered, depth not (as Vulkan)
  glGenSamplers(1, &linear_clamp_);
  glGenSamplers(1, &nearest_clamp_);
  for (GLuint s : {linear_clamp_, nearest_clamp_}) {
    const GLint f = s == linear_clamp_ ? GL_LINEAR : GL_NEAREST;
    glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, f);
    glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, f);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(s, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
  }
  return true;
}

void GlBackend::destroy_programs() {
  for (auto& plane : progs_)
    for (auto& row : plane)
      for (Prog& p : row)
        if (p.id) glDeleteProgram(p.id), p = Prog{};
  if (copy_prog_) glDeleteProgram(copy_prog_);
  copy_prog_ = 0;
  for (GLuint* s : {&vs_, &fs_, &fs_ztex_, &fs_dual_, &fs_ztex_dual_, &gs_line_, &copy_vs_, &copy_fs_})
    if (*s) glDeleteShader(*s), *s = 0;
#ifdef __APPLE__
  for (auto& row : fs_keeps_all_)
    for (GLuint& s : row)
      if (s) glDeleteShader(s), s = 0;
#endif
  for (auto& [k, s] : samplers_) glDeleteSamplers(1, &s);
  samplers_.clear();
  for (GLuint* s : {&linear_clamp_, &nearest_clamp_})
    if (*s) glDeleteSamplers(1, s), *s = 0;
  for (GLuint& s : last_sampler_) s = 0;
}

// The draw program of a shader variant: z texture (gx.frag -DZTEX), wide lines (gx_line.geom) and constant destination
// alpha (gx.frag -DDUAL_SRC, 0.8.1). macOS: also the alpha test (false: the shader without discard, fs_keeps_all_);
// its own heading keeps the other systems' code as it is.
#ifdef __APPLE__
Prog* GlBackend::gx_program(bool ztex, bool wide_line, bool dual, bool alpha_test) {
  Prog& p = progs_[(dual ? 1 : 0) + (alpha_test ? 0 : 2)][ztex ? 1 : 0][wide_line ? 1 : 0];
  if (p.id) return &p;
  GLuint fs = dual ? (ztex ? fs_ztex_dual_ : fs_dual_) : (ztex ? fs_ztex_ : fs_);
  if (!alpha_test) fs = fs_keeps_all_[dual ? 1 : 0][ztex ? 1 : 0];
#else
Prog* GlBackend::gx_program(bool ztex, bool wide_line, bool dual) {
  Prog& p = progs_[dual ? 1 : 0][ztex ? 1 : 0][wide_line ? 1 : 0];
  if (p.id) return &p;
  const GLuint fs = dual ? (ztex ? fs_ztex_dual_ : fs_dual_) : (ztex ? fs_ztex_ : fs_);
#endif
  p.id = wide_line ? link({vs_, gs_line_, fs}, "gx (wide lines)") : link({vs_, fs}, "gx");
  if (!p.id) return nullptr;
  if (const GLuint b = glGetUniformBlockIndex(p.id, "VU"); b != GL_INVALID_INDEX) glUniformBlockBinding(p.id, b, 0);
  if (const GLuint b = glGetUniformBlockIndex(p.id, "PU"); b != GL_INVALID_INDEX) glUniformBlockBinding(p.id, b, 1);
  if (const GLint l = glGetUniformLocation(p.id, "tex"); l >= 0) {
    const GLint units[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    glProgramUniform1iv(p.id, l, 8, units);
  }
  p.loc_ysign = glGetUniformLocation(p.id, "u_ysign");
  p.loc_line = glGetUniformLocation(p.id, "u_line");
  if (p.loc_ysign >= 0) glProgramUniform1f(p.id, p.loc_ysign, 1.0f);
  p.ysign = 1.0f;
  return &p;
}

GLuint GlBackend::sampler(const SamplerDesc& s) {
  auto it = samplers_.find(s);
  if (it != samplers_.end()) return it->second;
  const auto wrap = [](uint8_t w) -> GLint {
    return w == GX_REPEAT ? GL_REPEAT : (w == GX_MIRROR ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE);
  };
  const uint8_t f = s.min_filter;
  const bool lin = f == GX_LINEAR || f == GX_LIN_MIP_NEAR || f == GX_LIN_MIP_LIN;
  const bool mip_lin = f == GX_NEAR_MIP_LIN || f == GX_LIN_MIP_LIN;
  // always a mipmap mode, as Vulkan's samplers; without mipmaps the LOD range is [0, 0] (level 0 only)
  const GLint min = lin ? (mip_lin ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
                        : (mip_lin ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST);
  GLuint smp = 0;
  glGenSamplers(1, &smp);
  glSamplerParameteri(smp, GL_TEXTURE_MAG_FILTER, s.mag_filter == GX_NEAR ? GL_NEAREST : GL_LINEAR);
  glSamplerParameteri(smp, GL_TEXTURE_MIN_FILTER, min);
  glSamplerParameteri(smp, GL_TEXTURE_WRAP_S, wrap(s.wrap_s));
  glSamplerParameteri(smp, GL_TEXTURE_WRAP_T, wrap(s.wrap_t));
  glSamplerParameteri(smp, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
  // the GX range of the bias (-4 .. 3.99, the texture sharpness up to 4) within what the driver offers
  glSamplerParameterf(smp, GL_TEXTURE_LOD_BIAS, std::clamp(s.lod_bias, -max_lod_bias_, max_lod_bias_));
  const bool mips = f >= GX_NEAR_MIP_NEAR;
  glSamplerParameterf(smp, GL_TEXTURE_MIN_LOD, mips ? s.min_lod : 0.0f);
  glSamplerParameterf(smp, GL_TEXTURE_MAX_LOD, mips ? s.max_lod : 0.0f);
  // anisotropic filtering: 1 << max_aniso samples (2x, 4x: the game's own, on textures with detail levels; up to 16x
  // forced by the texture options, also without detail levels), at most what the driver offers (none on the plain 4.1
  // path)
  if (s.max_aniso > 0 && max_aniso_ > 0.0f && (mips || s.aniso_any_level))
    glSamplerParameterf(smp, GL_TEXTURE_MAX_ANISOTROPY,
                        std::min((float)(1u << std::min<uint32_t>(s.max_aniso, 4)), max_aniso_));
  samplers_[s] = smp;
  return smp;
}

// The texture options changed (the GX front end, before the next draw): the batch's draws are issued with the samplers
// they hold, then every sampler made so far is deleted (GL keeps one alive while the GPU still needs it) and every
// cache that holds one forgets it - the other context's bindings too (GL unbinds a deleted object only in the current
// one).
void GlBackend::drop_samplers() {
  const Scope scope(this);
  if (!scope.ok()) return;
  flush_batch();
  for (auto& [desc, smp] : samplers_) {
    for (Ctx* c : {&home_, &other_})
      for (GLuint& b : c->st.smp)
        if (b == smp) b = kUnknown;
    glDeleteSamplers(1, &smp);
  }
  samplers_.clear();
  for (GLuint& s : last_sampler_) s = 0;
}

// ---- textures -----------------------------------------------------------------------------------------------------

Tex GlBackend::make_tex(int w, int h, int levels, GLenum internal_format) {
  Tex t;
  w = std::max(1, w);
  h = std::max(1, h);
  int max_levels = 1;
  while ((std::max(w, h) >> max_levels) > 0) max_levels++;
  levels = std::clamp(levels, 1, max_levels);
  const bool depth = internal_format == GL_DEPTH_COMPONENT32F;
  const GLenum fmt = depth ? GL_DEPTH_COMPONENT : GL_RGBA, type = depth ? GL_FLOAT : GL_UNSIGNED_BYTE;
  glGenTextures(1, &t.id);
  t.serial = ++tex_serial_;
  bind_for_edit(t.id);
  if (glTexStorage2D) {
    glTexStorage2D(GL_TEXTURE_2D, levels, internal_format, w, h);
  } else {
    for (int l = 0; l < levels; l++)
      glTexImage2D(GL_TEXTURE_2D, l, (GLint)internal_format, std::max(1, w >> l), std::max(1, h >> l), 0, fmt, type,
                   nullptr);
  }
  // complete with exactly its levels (samplers decide the filtering; these are for use without a sampler)
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  t.w = w;
  t.h = h;
  t.levels = levels;
  for (int l = 0; l < levels; l++) t.bytes += (uint64_t)std::max(1, w >> l) * std::max(1, h >> l) * 4;
  tex_bytes_ += t.bytes;
  return t;
}

void GlBackend::free_tex(Tex& t) {
  if (!t.id) return;
  forget_efb(t);  // (an EFB's colour texture: the framebuffer objects that hold the EFB's images let them go)
  glDeleteTextures(1, &t.id);
  // GL unbinds a deleted texture in the current context only; both caches forget it (the name may be reused)
  for (Ctx* c : {&home_, &other_})
    for (GLuint& b : c->st.tex)
      if (b == t.id) b = kUnknown;
  tex_bytes_ -= t.bytes;
  t = Tex{};
}

void GlBackend::upload_texture_level(const Tex& t, int level, int width, int height, const uint8_t* rgba) {
  bind_for_edit(t.id);
  glTexSubImage2D(GL_TEXTURE_2D, level, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

TexId GlBackend::create_texture(int width, int height, int levels) {
  const Scope scope(this);
  if (!scope.ok()) return 0;
  const Tex t = make_tex(width, height, std::max(1, levels), GL_RGBA8);
  if (!t.id) return 0;
  TexId id;
  if (!free_ids_.empty()) {
    id = free_ids_.back();
    free_ids_.pop_back();
    textures_[id - 1] = t;
  } else {
    textures_.push_back(t);
    id = (TexId)textures_.size();
  }
  return id;
}

void GlBackend::upload_texture(TexId id, int level, int width, int height, const uint8_t* rgba) {
  const Scope scope(this);
  if (!scope.ok() || !id || id > textures_.size() || !textures_[id - 1].id) return;
  if (level >= textures_[id - 1].levels) return;
  if (textures_[id - 1].batch_mark == batch_serial_) flush_batch();  // pending draws sample the old contents
  upload_texture_level(textures_[id - 1], level, width, height, rgba);
}

void GlBackend::destroy_texture(TexId id) {
  const Scope scope(this);
  if (!scope.ok() || !id || id > textures_.size() || !textures_[id - 1].id) return;
  if (textures_[id - 1].batch_mark == batch_serial_) flush_batch();  // pending draws sample it
  free_tex(textures_[id - 1]);
  free_ids_.push_back(id);
}

// ---- streaming rings ---------------------------------------------------------------------------------------------

bool GlBackend::ring_init(Ring& r, size_t size) {
  r = Ring{};
  glGenBuffers(1, &r.buf);
  glBindBuffer(GL_COPY_WRITE_BUFFER, r.buf);
  if (glBufferStorage) {
    constexpr GLbitfield kFlags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    glBufferStorage(GL_COPY_WRITE_BUFFER, (GLsizeiptr)size, nullptr, kFlags);
    r.map = static_cast<uint8_t*>(glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr)size, kFlags));
    if (!r.map) {
      std::fprintf(stderr, "render: OpenGL: a persistent buffer of %zu bytes cannot be mapped\n", size);
      return false;
    }
  } else {
    glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)size, nullptr, GL_STREAM_DRAW);
  }
  r.size = size;
  buf_bytes_ += size;
  return true;
}

void GlBackend::ring_free(Ring& r) {
  if (!r.buf) return;
  if (r.map) {
    glBindBuffer(GL_COPY_WRITE_BUFFER, r.buf);
    glUnmapBuffer(GL_COPY_WRITE_BUFFER);
  }
  for (GLsync& f : r.fence)
    if (f) glDeleteSync(f), f = nullptr;
  glDeleteBuffers(1, &r.buf);
  buf_bytes_ -= r.size;
  r = Ring{};
}

void GlBackend::fence_pending(Ring& r) {
  if (!r.pending) return;
  for (int i = 0; i < Ring::kSegs; i++) {
    if (!(r.pending & (1u << i))) continue;
    if (r.fence[i]) glDeleteSync(r.fence[i]);
    r.fence[i] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  }
  r.pending = 0;
}

// Room for `bytes` at an `align`ed offset. An allocation never spans two quarters; entering a quarter waits until the
// GPU finished the draws that read it in the previous lap, and a quarter left behind is fenced at the next allocation
// (after the draw that used it was issued; Ring::epoch makes later draws write their uniform blocks again instead of
// reading the old quarter). So a region is only written while the GPU no longer reads it: by memcpy into the
// persistent mapping, or (the plain 4.1 path) by the glBufferSubData of a batch (ring_write; a quarter change first
// issues the batch, flush_batch, which then fences the quarters left behind). Measured on the test PC (9000 frames of
// title_to_race.txt, headless, virtual time) before batches: persistent mapping 15 s, an unsynchronized map per draw
// 35 s, glBufferSubData per draw 46 s (with orphaning instead of fences, too), maps without invalidation 68 s.
size_t GlBackend::ring_alloc(Ring& r, size_t bytes, size_t align) {
  if (!batching_) fence_pending(r);
  if (bytes > r.size) return kNone;
  size_t off = align_up(r.head, align);
  const size_t seg = r.size / Ring::kSegs;
  // more than a quarter at once (not seen in the game; with the alignment: an allocation moved to the start of a
  // quarter must still end in it): wait for the GPU, use the ring from 0
  if (bytes + align > seg) {
    if (batching_) flush_batch();
    const stall::Block blocked("gl finish (a large upload)");  // the stall catcher's (stall_marker.h)
    glFinish();
    for (GLsync& f : r.fence)
      if (f) glDeleteSync(f), f = nullptr;
    const int last = (int)((bytes - 1) / seg);
    for (int i = 0; i < last; i++) r.pending |= 1u << i;
    r.seg = last;
    r.epoch++;
    r.head = bytes;
    return 0;
  }
  if (off + bytes > r.size) {
    off = 0;  // the ring starts again
  } else if (off / seg != (off + bytes - 1) / seg) {
    off = align_up((off + bytes - 1) / seg * seg, align);  // the start of the next quarter
    if (off + bytes > r.size) off = 0;
  }
  const int target = (int)(off / seg);
  if (batching_ && r.seg != target) flush_batch();  // the batch's draws read the quarter left behind
  while (r.seg != target) {
    r.epoch++;
    r.pending |= 1u << r.seg;
    r.seg = (r.seg + 1) % Ring::kSegs;
    if (GLsync f = r.fence[r.seg]) {
      const stall::Block blocked("gl fence wait (the upload ring)");
      while (glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull) == GL_TIMEOUT_EXPIRED) {
      }
      glDeleteSync(f);
      r.fence[r.seg] = nullptr;
    }
  }
  r.head = off + bytes;
  return off;
}

// The plain 4.1 path (no persistent mapping): a batch's writes are gathered in CPU memory (Ring::stage, the ring's
// bytes from stage_off on: a batch writes forward inside one quarter, ring_alloc issues it before it leaves the
// quarter) and written into the ring with one glBufferSubData per ring when the batch is issued (flush_batch): two
// buffer writes per batch instead of two maps per draw. Measured on the test PC (Grand Prix race, 30 machines, ~720
// draws a frame; the alternatives: one unsynchronized map per batch to the end of the quarter, or of 1 MB, written
// directly, or the staging copied through a map): glBufferSubData of the staging was the cheapest by far (the
// driver's map of a big range cost 0.1-0.5 ms each).
void GlBackend::ring_write(Ring& r, size_t off, const void* a, size_t na, const void* b, size_t nb) {
  if (r.map) {  // (write only: the mapping may be write-combined)
    std::memcpy(r.map + off, a, na);
    if (nb) std::memcpy(r.map + off + na, b, nb);
    return;
  }
  const size_t n = na + nb;
  if (r.stage_len && off < r.stage_off + r.stage_len) flush_batch();  // (not expected: batches write forward)
  if (!r.stage_len) r.stage_off = off;
  const size_t end = off + n - r.stage_off;
  if (r.stage.size() < end) r.stage.resize(std::max(end, r.stage.size() * 2));
  std::memcpy(r.stage.data() + (off - r.stage_off), a, na);
  if (nb) std::memcpy(r.stage.data() + (off - r.stage_off) + na, b, nb);
  r.stage_len = end;
}

// The staged bytes of the batch into the ring (the GPU reads them from the draws issued after this).
void GlBackend::ring_upload_batch(Ring& r) {
  if (!r.stage_len) return;
  glBindBuffer(GL_COPY_WRITE_BUFFER, r.buf);
  glBufferSubData(GL_COPY_WRITE_BUFFER, (GLintptr)r.stage_off, (GLsizeiptr)r.stage_len, r.stage.data());
  r.stage_len = 0;
}

// The plain 4.1 path: what the batch wrote goes into the rings, then its draws are issued in order, then the ring
// quarters left behind meanwhile are fenced (their last readers are issued now). Inert with persistent rings.
void GlBackend::flush_batch() {
  if (!batching_) return;
  ring_upload_batch(vring_);
  ring_upload_batch(uring_);
  if (!batch_.empty()) {
    for (const DrawCmd& d : batch_) issue_draw(d);
    batches_++;
    batched_draws_ += batch_.size();
    batch_.clear();
  }
  batch_serial_++;
  fence_pending(vring_);
  fence_pending(uring_);
}

// ---- state cache ---------------------------------------------------------------------------------------------------

void GlBackend::reset_state() {
  State& s = st();
  s = State{};
  glUseProgram(0);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  glBindVertexArray(0);
  glViewportIndexedf(0, 0.0f, 0.0f, 1.0f, 1.0f);
  s.vp[2] = s.vp[3] = 1.0f;
  glDepthRange(0.0, 1.0);
  s.depth[0] = 0.0f, s.depth[1] = 1.0f;
  glScissor(0, 0, 1, 1);
  s.sc[2] = s.sc[3] = 1;
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_CULL_FACE);
  glCullFace(GL_BACK);
  s.cull_face = GL_BACK;
  glDisable(GL_DEPTH_TEST);
  glDepthMask(GL_TRUE);
  s.depth_write = true;
  glDepthFunc(GL_LESS);
  s.depth_func = GL_LESS;
  glDisable(GL_BLEND);
  glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
  s.blend_f[0] = s.blend_f[2] = GL_ONE;
  s.blend_f[1] = s.blend_f[3] = GL_ZERO;
  glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
  s.blend_eq[0] = s.blend_eq[1] = GL_FUNC_ADD;
  glDisable(GL_COLOR_LOGIC_OP);
  glLogicOp(GL_COPY);
  s.logic_op = GL_COPY;
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  s.color_mask = 15;
  glDisable(GL_MULTISAMPLE);  // (edge smoothing turns them on for the EFB's draws: issue_draw)
  glDisable(GL_SAMPLE_SHADING);
  glMinSampleShading(1.0f);
  for (int i = 7; i >= 0; i--) {
    glActiveTexture(GL_TEXTURE0 + i);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindSampler((GLuint)i, 0);
  }
  s.unit = 0;
  s.ubo[0] = s.ubo[1] = kUnknown;
}

void GlBackend::use_program(GLuint p) {
  if (st().program != p) glUseProgram(p), st().program = p;
}

void GlBackend::bind_draw_fbo(GLuint f) {
  if (st().draw_fbo != f) glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f), st().draw_fbo = f;
}

void GlBackend::bind_read_fbo(GLuint f) {
  if (st().read_fbo != f) glBindFramebuffer(GL_READ_FRAMEBUFFER, f), st().read_fbo = f;
}

void GlBackend::bind_vao(GLuint v) {
  if (st().vao != v) glBindVertexArray(v), st().vao = v;
}

void GlBackend::set_cap(GLenum cap, bool on, bool& cached) {
  if (cached == on) return;
  if (on)
    glEnable(cap);
  else
    glDisable(cap);
  cached = on;
}

void GlBackend::set_viewport(float x, float y, float w, float h) {
  State& s = st();
  if (s.vp[0] == x && s.vp[1] == y && s.vp[2] == w && s.vp[3] == h) return;
  glViewportIndexedf(0, x, y, w, h);
  s.vp[0] = x, s.vp[1] = y, s.vp[2] = w, s.vp[3] = h;
}

void GlBackend::set_depth_range(float n, float f) {
  State& s = st();
  if (s.depth[0] == n && s.depth[1] == f) return;
  glDepthRange(n, f);
  s.depth[0] = n, s.depth[1] = f;
}

void GlBackend::set_scissor(bool on, int x, int y, int w, int h) {
  State& s = st();
  set_cap(GL_SCISSOR_TEST, on, s.scissor);
  if (!on || (s.sc[0] == x && s.sc[1] == y && s.sc[2] == w && s.sc[3] == h)) return;
  glScissor(x, y, w, h);
  s.sc[0] = x, s.sc[1] = y, s.sc[2] = w, s.sc[3] = h;
}

void GlBackend::set_color_mask(uint8_t mask) {
  if (st().color_mask == mask) return;
  glColorMask((mask & 1) != 0, (mask & 2) != 0, (mask & 4) != 0, (mask & 8) != 0);
  st().color_mask = mask;
}

void GlBackend::set_depth(bool test, bool write, GLenum func) {
  State& s = st();
  set_cap(GL_DEPTH_TEST, test, s.depth_test);
  if (s.depth_write != write) glDepthMask(write ? GL_TRUE : GL_FALSE), s.depth_write = write;
  if (s.depth_func != func) glDepthFunc(func), s.depth_func = func;
}

void GlBackend::set_cull(bool on, GLenum face) {
  State& s = st();
  set_cap(GL_CULL_FACE, on, s.cull);
  if (on && s.cull_face != face) glCullFace(face), s.cull_face = face;
}

// (no blend constant: constant destination alpha is made by dual-source blending since 0.8.1, no GL blend reads it)
void GlBackend::set_blend(bool on, const GLenum f[4], const GLenum eq[2]) {
  State& s = st();
  set_cap(GL_BLEND, on, s.blend);
  if (on) {
    if (std::memcmp(s.blend_f, f, sizeof s.blend_f) != 0) {
      glBlendFuncSeparate(f[0], f[1], f[2], f[3]);
      std::memcpy(s.blend_f, f, sizeof s.blend_f);
    }
    if (s.blend_eq[0] != eq[0] || s.blend_eq[1] != eq[1]) {
      glBlendEquationSeparate(eq[0], eq[1]);
      s.blend_eq[0] = eq[0], s.blend_eq[1] = eq[1];
    }
  }
}

void GlBackend::set_logic(bool on, GLenum op) {
  State& s = st();
  set_cap(GL_COLOR_LOGIC_OP, on, s.logic);
  if (on && s.logic_op != op) glLogicOp(op), s.logic_op = op;
}

void GlBackend::bind_texture(int unit, GLuint tex, GLuint smp) {
  State& s = st();
  if (s.tex[unit] != tex) {
    if (s.unit != unit) glActiveTexture(GL_TEXTURE0 + (GLenum)unit), s.unit = unit;
    glBindTexture(GL_TEXTURE_2D, tex);
    s.tex[unit] = tex;
  }
  if (s.smp[unit] != smp) glBindSampler((GLuint)unit, smp), s.smp[unit] = smp;
}

void GlBackend::bind_for_edit(GLuint tex) {
  State& s = st();
  if (s.unit != 0) glActiveTexture(GL_TEXTURE0), s.unit = 0;
  if (s.tex[0] != tex) glBindTexture(GL_TEXTURE_2D, tex), s.tex[0] = tex;
}

void GlBackend::bind_ubo(int index, GLuint buf, size_t off, size_t size) {
  State& s = st();
  if (s.ubo[index] == buf && s.ubo_off[index] == off) return;
  glBindBufferRange(GL_UNIFORM_BUFFER, (GLuint)index, buf, (GLintptr)off, (GLsizeiptr)size);
  s.ubo[index] = buf;
  s.ubo_off[index] = off;
}

void GlBackend::no_raster_ops() {
  State& s = st();
  set_cap(GL_BLEND, false, s.blend);
  set_cap(GL_COLOR_LOGIC_OP, false, s.logic);
  set_cap(GL_DEPTH_TEST, false, s.depth_test);
  set_cap(GL_CULL_FACE, false, s.cull);
  set_cap(GL_SCISSOR_TEST, false, s.scissor);
}

// ---- draws ---------------------------------------------------------------------------------------------------------

void GlBackend::draw(const DrawCall& dc) {
  const Scope scope(this);
  if (!scope.ok() || !dc.vertex_count || !dc.index_count || !dc.vu || !dc.pu) return;
  efb_gen_++;
  gpu_time_begin();
  DrawCmd d;
  // vertices and indices already in a finished static buffer (frame interpolation's replays): nothing to copy
  const StaticBuf* sb =
      dc.buf && dc.buf <= statics_.size() && statics_[dc.buf - 1].ready ? &statics_[dc.buf - 1] : nullptr;
  size_t vo, io;
  if (sb) {
    vo = (size_t)dc.buf_first_vertex * sizeof(GpuVertex);
    io = (size_t)dc.buf_first_index * 4;
    d.static_buf = sb->buf;
  } else {
    // vertices and indices (one allocation: an orphaned ring must not lose the vertices of this draw)
    const size_t vbytes = (size_t)dc.vertex_count * sizeof(GpuVertex), ibytes = (size_t)dc.index_count * 4;
    vo = ring_alloc(vring_, vbytes + ibytes, sizeof(GpuVertex));  // vertices are addressed by base vertex
    if (vo == kNone) {
      std::fprintf(stderr, "render: draw of %u vertices does not fit the vertex ring\n", dc.vertex_count);
      return;
    }
    io = vo + vbytes;
    ring_write(vring_, vo, dc.vertices, vbytes, dc.indices, ibytes);
  }
  // uniform blocks: written again only when they changed (or the ring moved on to another quarter)
  bool need_vu = vu_off_ == kNone || vu_epoch_ != uring_.epoch || vu_version_ != dc.vu_version;
  bool need_pu = pu_off_ == kNone || pu_epoch_ != uring_.epoch || pu_version_ != dc.pu_version;
  if (need_vu || need_pu) {
    const size_t va = align_up(sizeof(VertexUniforms), (size_t)ubo_align_);
    const size_t pa = align_up(sizeof(PixelUniforms), (size_t)ubo_align_);
    const uint64_t epoch = uring_.epoch;
    size_t off = ring_alloc(uring_, (need_vu ? va : 0) + (need_pu ? pa : 0), (size_t)ubo_align_);
    if (uring_.epoch != epoch && !(need_vu && need_pu)) {  // another quarter: the other block is written again too
      need_vu = need_pu = true;
      off = ring_alloc(uring_, va + pa, (size_t)ubo_align_);
    }
    // both blocks (as far as needed) in one write: the vertex block padded to the uniform buffer offset alignment
    if (ustage_.size() < va + pa) ustage_.resize(va + pa);
    uint8_t* staged = ustage_.data();
    size_t n = 0;
    if (need_vu) {
      VertexUniforms* u = reinterpret_cast<VertexUniforms*>(staged);
      std::memcpy(u, dc.vu, sizeof *u);
      // line width and point size: square, in vertical EFB pixels (as Vulkan; the shadow pass's pixels: tsy)
      u->raster[0] = dc.vu->raster[0] * (float)tsy();
      u->raster[1] = dc.vu->raster[1] * (float)tsy();
      vu_off_ = off;
      vu_epoch_ = uring_.epoch;
      vu_version_ = dc.vu_version;
      n = need_pu ? va : sizeof(VertexUniforms);
    }
    if (need_pu) {
      PixelUniforms* u = reinterpret_cast<PixelUniforms*>(staged + n);
      std::memcpy(u, dc.pu, sizeof *u);
      u->efb[0] = (float)tsx();
      u->efb[1] = (float)tsy();
      pu_off_ = off + n;
      pu_epoch_ = uring_.epoch;
      pu_version_ = dc.pu_version;
      n += sizeof(PixelUniforms);
    }
    ring_write(uring_, off, staged, n);
  }
  d.vu_off = vu_off_;
  d.pu_off = pu_off_;

  const RasterState& rs = dc.rs;
  const int isx = tsx(), isy = tsy();  // (EFB pixels, or the shadow pass target's)
  const float sx = (float)isx, s = (float)isy;
  // lines wider than one pixel: the geometry shader's rectangles (gx_line.geom), as wide as Vulkan's lines
  const float line = std::max(1.0f, dc.vu->raster[0] * s);
  d.wide_line = rs.topology == Topology::Lines && line > 1.0f;
  // constant destination alpha (GXSetDstAlpha) by dual-source blending, as Vulkan (vk_pipelines.cpp make_gx_pipeline;
  // docs/RENDERER.md "Constant destination alpha"); not when a logic op is performed (OpenGL always performs it, so:
  // never with GX_BM_LOGIC; the logic op then works on the TEV's alpha, an approximation the game never meets)
  const bool dual = rs.dst_alpha && (rs.blend_type & 3u) != GX_BM_LOGIC;
#ifdef __APPLE__
  d.prog = gx_program(rs.z_texture, d.wide_line, dual, rs.alpha_test);
#else
  d.prog = gx_program(rs.z_texture, d.wide_line, dual);
#endif
  if (!d.prog) return;

  // viewport (native EFB pixels scaled per axis, as Vulkan); GL has no negative heights: the shader flips instead
  float vx = dc.viewport[0] * sx, vy = dc.viewport[1] * s, vw = dc.viewport[2] * sx, vh = dc.viewport[3] * s;
  if (vw <= 0.0f) vw = 1.0f;
  if (vh == 0.0f) vh = 1.0f;
  if (vh < 0.0f) {
    vy += vh;
    vh = -vh;
    d.ysign = -1.0f;
  }
  d.vp[0] = vx, d.vp[1] = vy, d.vp[2] = vw, d.vp[3] = vh;
  d.depth[0] = std::clamp(dc.viewport[4], 0.0f, 1.0f);
  d.depth[1] = std::clamp(dc.viewport[5], 0.0f, 1.0f);
  d.line[0] = line, d.line[1] = vw, d.line[2] = vh, d.line[3] = 0.0f;
  d.sc[0] = dc.scissor.x * isx, d.sc[1] = dc.scissor.y * isy;
  d.sc[2] = dc.scissor.w * isx, d.sc[3] = dc.scissor.h * isy;

  // fixed-function state
  d.cull_face = GL_BACK;
  if (rs.topology == Topology::Triangles) {
    if (rs.cull == GX_CULL_FRONT)
      d.cull = true, d.cull_face = GL_FRONT;
    else if (rs.cull == GX_CULL_BACK)
      d.cull = true, d.cull_face = GL_BACK;
    else if (rs.cull == GX_CULL_ALL)
      d.cull = true, d.cull_face = GL_FRONT_AND_BACK;
  }
  d.z_test = rs.z_enable;
  d.z_write = rs.z_enable && rs.z_update;
  d.z_func = GL_NEVER + (rs.z_func & 7u);  // GXCompare has GL's order
  d.color_mask = (uint8_t)((rs.color_update ? 7 : 0) | (rs.alpha_update ? 8 : 0));
  const uint32_t type = rs.blend_type & 3u;
  GLenum* f = d.blend_f;
  GLenum* eq = d.blend_eq;
  f[0] = f[2] = GL_ONE, f[1] = f[3] = GL_ZERO, eq[0] = eq[1] = GL_FUNC_ADD;
  d.logic = type == GX_BM_LOGIC;  // (logic ops work on the RGBA8 EFB in core profiles; blending is off then)
  if (type == GX_BM_BLEND) {
    d.blend = true;
    f[0] = f[2] = src_factor(rs.blend_src);
    f[1] = f[3] = dst_factor(rs.blend_dst);
  } else if (type == GX_BM_SUBTRACT) {
    d.blend = true;
    f[1] = f[3] = GL_ONE;
    eq[0] = eq[1] = GL_FUNC_REVERSE_SUBTRACT;
  }
  if (dual) {  // constant destination alpha: the shader's alpha is the constant, written as it is
    const auto src1 = [](GLenum v) -> GLenum {
      return v == GL_SRC_ALPHA ? GL_SRC1_ALPHA : (v == GL_ONE_MINUS_SRC_ALPHA ? GL_ONE_MINUS_SRC1_ALPHA : v);
    };
    f[0] = src1(f[0]);
    f[1] = src1(f[1]);
    f[2] = GL_ONE;
    f[3] = GL_ZERO;
    eq[1] = GL_FUNC_ADD;
  }
  d.logic_op = GL_CLEAR + (rs.logic_op & 15u);  // GXLogicOp has GL's order

  // textures
  for (int i = 0; i < 8; i++) {
    GLuint tex = white_.id, smp = nearest_clamp_;
    const TexId t = dc.tex[i];
    if (t && t <= textures_.size() && textures_[t - 1].id) {
      tex = textures_[t - 1].id;
      textures_[t - 1].batch_mark = batch_serial_;  // (a change of it first issues the batch: upload / destroy)
      if (!last_sampler_[i] || !(dc.samp[i] == last_sampler_desc_[i])) {
        last_sampler_[i] = sampler(dc.samp[i]);
        last_sampler_desc_[i] = dc.samp[i];
      }
      smp = last_sampler_[i];
    }
    d.tex[i] = tex;
    d.smp[i] = smp;
  }

  d.mode = rs.topology == Topology::Points ? GL_POINTS : rs.topology == Topology::Lines ? GL_LINES : GL_TRIANGLES;
  d.count = (GLsizei)dc.index_count;
  d.io = io;
  d.base_vertex = (GLint)(vo / sizeof(GpuVertex));
  if (batching_) {
    batch_.push_back(d);
    if (batch_.size() >= kBatchDraws) flush_batch();
  } else {
    issue_draw(d);
  }
}

// The GL calls of a prepared draw (through the state cache), on the current context.
void GlBackend::issue_draw(const DrawCmd& d) {
  Ctx& c = *cur_;
  Prog* p = d.prog;
  bind_draw_fbo(efb_fbo(c));
  use_program(p->id);
  if (d.static_buf)
    bind_static_vao(c, d.static_buf);
  else
    bind_vao(c.vao);
  bind_ubo(0, uring_.buf, d.vu_off, sizeof(VertexUniforms));
  bind_ubo(1, uring_.buf, d.pu_off, sizeof(PixelUniforms));
  set_viewport(d.vp[0], d.vp[1], d.vp[2], d.vp[3]);
  set_depth_range(d.depth[0], d.depth[1]);
  if (p->ysign != d.ysign && p->loc_ysign >= 0) glProgramUniform1f(p->id, p->loc_ysign, d.ysign), p->ysign = d.ysign;
  if (d.wide_line && p->loc_line >= 0 && std::memcmp(d.line, p->line, sizeof d.line) != 0) {
    glProgramUniform4fv(p->id, p->loc_line, 1, d.line);
    std::memcpy(p->line, d.line, sizeof d.line);
  }
  set_scissor(true, d.sc[0], d.sc[1], d.sc[2], d.sc[3]);
  set_cull(d.cull, d.cull_face);
  set_depth(d.z_test, d.z_write, d.z_func);
  set_color_mask(d.color_mask);
  set_logic(d.logic, d.logic_op);
  set_blend(d.blend, d.blend_f, d.blend_eq);
  // edge smoothing (gl_msaa.cpp): multisampled rasterisation into the EFB's renderbuffers, every sample shaded for
  // supersampling (off: as before, nothing is called; development: blended draws without it, aliased_blends_)
  // (the shadow pass's target is single-sampled: nothing to switch on there)
  const bool ms = samples_ > 1 && !pass_on_;
  set_cap(GL_MULTISAMPLE, ms && !(aliased_blends_ && d.blend), c.st.multisample);
  set_cap(GL_SAMPLE_SHADING, ms && sample_shading_, c.st.sample_shading);
  for (int i = 0; i < 8; i++) bind_texture(i, d.tex[i], d.smp[i]);
  glDrawElementsBaseVertex(d.mode, d.count, GL_UNSIGNED_INT, reinterpret_cast<const void*>(d.io), d.base_vertex);
}

// ---- clears and copies ---------------------------------------------------------------------------------------------

// glClear inside the scissor rectangle with the channel masks: the exact colour and depth values (the Vulkan backend
// draws a triangle with the same values; GL's clear needs no shader and does not round the depth through z * 2 - 1).
void GlBackend::clear_efb(const Rect& r, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24) {
  const Scope scope(this);
  if (!scope.ok() || !(color || alpha || depth)) return;
  flush_batch();
  efb_gen_++;
  // the shadow pass (begin_pass): its target is cleared now, the EFB when the pass ends
  if (pass_on_) pass_clears_.push_back({r, color, alpha, depth, {rgba[0], rgba[1], rgba[2], rgba[3]}, z24});
  const int x0 = std::min(std::clamp(r.x, 0, kEfbW) * tsx(), efb_color_.w);
  const int y0 = std::min(std::clamp(r.y, 0, kEfbH) * tsy(), efb_color_.h);
  const int x1 = std::min(std::clamp(r.x + r.w, 0, kEfbW) * tsx(), efb_color_.w);
  const int y1 = std::min(std::clamp(r.y + r.h, 0, kEfbH) * tsy(), efb_color_.h);
  if (x1 <= x0 || y1 <= y0) return;
  gpu_time_begin();
  bind_draw_fbo(efb_fbo(*cur_));
  set_scissor(true, x0, y0, x1 - x0, y1 - y0);
  GLbitfield bits = 0;
  if (color || alpha) {
    set_color_mask((uint8_t)((color ? 7 : 0) | (alpha ? 8 : 0)));
    glClearColor(rgba[0] / 255.0f, rgba[1] / 255.0f, rgba[2] / 255.0f, rgba[3] / 255.0f);
    bits |= GL_COLOR_BUFFER_BIT;
  }
  if (depth) {
    set_depth(st().depth_test, true, st().depth_func);
    glClearDepth((double)(float)((z24 & 0xFFFFFF) / 16777215.0));  // the float the Vulkan backend writes
    bits |= GL_DEPTH_BUFFER_BIT;
  }
  glClear(bits);
}

// Renders the copy shader over `dst` (the EFB sampled as textures).
void GlBackend::run_copy(Tex& dst, const EfbCopy& c) {
  gpu_time_begin();
  // edge smoothing: the part of the multisampled EFB the copy reads, resolved (gl_msaa.cpp; nothing without it, and
  // nothing in the shadow pass, whose target is single-sampled), its depth only for a copy of a Z format
  const int isx = tsx(), isy = tsy();
  resolve_efb(copy_source_rect(c.src.x, c.src.y, c.src.w, c.src.h, isx, isy, efb_color_.w, efb_color_.h), c.depth);
  Ctx& x = *cur_;
  bind_draw_fbo(x.fbo_draw);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst.id, 0);
  no_raster_ops();
  set_color_mask(15);
  set_viewport(0.0f, 0.0f, (float)dst.w, (float)dst.h);
  use_program(copy_prog_);
  const float sx = (float)isx, s = (float)isy;
  const float src[4] = {c.src.x * sx, c.src.y * s, c.src.w * sx, c.src.h * s};
  const float inv[4] = {1.0f / (float)efb_color_.w, 1.0f / (float)efb_color_.h, s,
                        c.gamma == GX_GM_1_7 ? 1.7f : (c.gamma == GX_GM_2_2 ? 2.2f : 1.0f)};
  const float above = (c.vfilter[0] + c.vfilter[1]) / 64.0f, mid = (c.vfilter[2] + c.vfilter[3] + c.vfilter[4]) / 64.0f,
              below = (c.vfilter[5] + c.vfilter[6]) / 64.0f;
  const float vf[4] = {above, mid, below, 0.0f};
  const bool filter = c.vfilter_on && (above != 0.0f || below != 0.0f || mid != 1.0f);
  // (bits 5 and 6: the console colours of 0.4.0, copy.frag)
  const GLuint info[4] = {c.format,
                          (c.depth ? 1u : 0u) | (c.intensity ? 2u : 0u) | (c.efb_alpha ? 0u : 4u) | (c.half ? 8u : 0u) |
                              (filter ? 16u : 0u) | (c.six_bit ? 32u : 0u) | (c.dither ? 64u : 0u),
                          (GLuint)isx, 0u};
  glProgramUniform4fv(copy_prog_, copy_loc_[0], 1, src);
  glProgramUniform4fv(copy_prog_, copy_loc_[1], 1, inv);
  glProgramUniform4fv(copy_prog_, copy_loc_[2], 1, vf);
  glProgramUniform4uiv(copy_prog_, copy_loc_[3], 1, info);
  bind_texture(0, efb_color_.id, linear_clamp_);
  bind_texture(1, efb_depth_.id, nearest_clamp_);
  bind_vao(x.vao_empty);
  glDrawArrays(GL_TRIANGLES, 0, 3);
}

TexId GlBackend::copy_to_texture(const EfbCopy& c, int& out_w, int& out_h, TexId reuse) {
  const Scope scope(this);
  if (!scope.ok()) return 0;
  flush_batch();
  const int nw = std::max(1, c.half ? c.src.w / 2 : c.src.w), nh = std::max(1, c.half ? c.src.h / 2 : c.src.h);
  const int w = nw * tsx(), h = nh * tsy();
  // the shadow pass: a mipmap copy (the game's 2x2 box-filtered copy) gets all its detail levels, made from the copy
  // (pass_mipmaps), so that the bigger shadow texture does not flicker where it is drawn small
  int levels = 1;
  if (pass_on_ && c.half)
    while ((std::max(w, h) >> levels) > 0) levels++;
  if (reuse && reuse <= textures_.size()) {
    // the copy the game makes again: overwrite the old picture in place (GL orders it after the draws before it)
    Tex& old = textures_[reuse - 1];
    if (old.id && old.copy_target && old.w == w && old.h == h && old.levels == levels) {
      run_copy(old, c);
      if (levels > 1) pass_mipmaps(old);
      out_w = w;
      out_h = h;
      return reuse;
    }
  }
  Tex t = make_tex(w, h, levels, GL_RGBA8);
  if (!t.id) return 0;
  t.copy_target = true;
  run_copy(t, c);
  if (levels > 1) pass_mipmaps(t);
  TexId id;
  if (!free_ids_.empty()) {
    id = free_ids_.back();
    free_ids_.pop_back();
    textures_[id - 1] = t;
  } else {
    textures_.push_back(t);
    id = (TexId)textures_.size();
  }
  out_w = t.w;
  out_h = t.h;
  return id;
}

void GlBackend::copy_to_display(const EfbCopy& c, const void* xfb) {
  const Scope scope(this);
  if (!scope.ok()) return;
  flush_batch();
  const int w = std::max(1, c.src.w) * scale_x_;
  const int h = std::max(1, (int)std::lround(c.src.h * c.yscale)) * scale_y_;
  auto it = displays_.find(xfb);
  if (it == displays_.end()) {
    if (displays_.size() >= 6 && !display_order_.empty()) {  // keep a few frame buffers only
      auto old = displays_.find(display_order_.front());
      if (old != displays_.end()) {
        free_tex(old->second);
        displays_.erase(old);
      }
      display_order_.erase(display_order_.begin());
    }
    it = displays_.emplace(xfb, Tex{}).first;
    display_order_.push_back(xfb);
  }
  Tex& img = it->second;
  if (!img.id || img.w != w || img.h != h) {
    free_tex(img);
    img = make_tex(w, h, 1, GL_RGBA8);
    if (!img.id) return;
  }
  if (Tex* post = post_aa_source(w, h)) {  // post-process smoothing (gl_postaa.cpp): copy, then smooth into img
    run_copy(*post, c);
    post_aa_run(img);
  } else {
    run_copy(img, c);
  }
  img.shown_at = c.aspect;
  last_display_ = xfb;
  have_display_ = true;
  fence_home();  // a present on another thread waits for this picture
}

// ---- the shadow pass (0.4.0; docs/RENDERER.md "Shadow pass", backend.h begin_pass / end_pass) --------------------
// As the Vulkan backend's (vk_shadowpass.cpp): the pass target's textures take the EFB's place (efb_color_ /
// efb_depth_; edge smoothing's renderbuffers put aside), every draw, clear and copy uses them at the pass's pixels per
// native pixel (tsx / tsy) through the context's framebuffer object of the target (efb_fbo -> pass_fbo); a mipmap copy
// gets its other detail levels by linear 2:1 blits (pass_mipmaps); the pass's clears are done on the EFB too when it
// ends. Single-sampled (no blending differences between runs, unlike multisampled blends: gl_msaa.cpp). The frame
// interpolation's replays use the second target (replay_).

GLuint GlBackend::pass_fbo(Ctx& c) {
  const int ci = &c == &home_ ? 0 : 1;
  GLuint& f = pass_fbo_[ci][pass_which_];
  if (!f) glGenFramebuffers(1, &f);
  if (pass_fbo_serial_[ci][pass_which_] != efb_color_.serial) {
    bind_draw_fbo(f);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, efb_color_.id, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, efb_depth_.id, 0);
    pass_fbo_serial_[ci][pass_which_] = efb_color_.serial;
  }
  return f;
}

void GlBackend::free_pass_target(int which) {
  PassTarget& t = pass_targets_[which];
  for (int ci = 0; ci < 2; ci++) {
    if (!t.color.serial || pass_fbo_serial_[ci][which] != t.color.serial) continue;
    pass_fbo_serial_[ci][which] = 0;
    // GL lets a deleted texture go only from the current context's framebuffer objects; the other context's lets it go
    // when it attaches the next target (pass_fbo)
    if (cur_ == (ci == 0 ? &home_ : &other_) && pass_fbo_[ci][which]) {
      bind_draw_fbo(pass_fbo_[ci][which]);
      glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
      glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    }
  }
  free_tex(t.color);
  free_tex(t.depth);
}

bool GlBackend::begin_pass(int mult, const Rect& r) {
  if (pass_on_ || mult < 2 || r.x < 0 || r.y < 0 || r.w <= 0 || r.h <= 0 || !efb_color_.id) return false;
  const Scope scope(this);
  if (!scope.ok()) return false;
  const int sx = scale_x_ * mult, sy = scale_y_ * mult;
  const int w = (r.x + r.w) * sx, h = (r.y + r.h) * sy;
  if (w > max_texture_size_ || h > max_texture_size_) return false;
  flush_batch();  // (the batch's draws go to the EFB)
  const int which = replay_ ? 1 : 0;
  PassTarget& t = pass_targets_[which];
  const bool fresh = !t.color.id || t.color.w != w || t.color.h != h;
  if (fresh) {
    free_pass_target(which);
    t.color = make_tex(w, h, 1, GL_RGBA8);
    t.depth = make_tex(w, h, 1, GL_DEPTH_COMPONENT32F);
    if (!t.color.id || !t.depth.id) {
      free_pass_target(which);
      return false;
    }
  }
  std::swap(efb_color_, t.color);
  std::swap(efb_depth_, t.depth);
  std::swap(efb_ms_, pass_ms_);
  pass_on_ = true;
  pass_which_ = which;
  pass_sx_ = sx;
  pass_sy_ = sy;
  if (fresh) {  // cleared once, like the EFB (create_efb); the game's passes clear or fill what they read first
    bind_draw_fbo(pass_fbo(*cur_));
    const GLenum status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
      std::fprintf(stderr, "render: OpenGL: the shadow pass target (%dx%d) is not a complete framebuffer (0x%04X)\n", w,
                   h, status);
      std::swap(efb_color_, t.color);
      std::swap(efb_depth_, t.depth);
      std::swap(efb_ms_, pass_ms_);
      pass_on_ = false;
      free_pass_target(which);
      return false;
    }
    no_raster_ops();
    set_color_mask(15);
    set_depth(false, true, st().depth_func);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  }
  pass_clears_.clear();
  vu_off_ = pu_off_ = kNone;  // the uniform blocks again, with the pass's pixels per native pixel
  efb_gen_++;
  return true;
}

void GlBackend::end_pass() {
  if (!pass_on_) return;
  {
    const Scope scope(this);
    if (scope.ok()) flush_batch();  // (the batch's draws go to the pass target)
  }
  PassTarget& t = pass_targets_[pass_which_];
  std::swap(efb_color_, t.color);
  std::swap(efb_depth_, t.depth);
  std::swap(efb_ms_, pass_ms_);
  pass_on_ = false;
  vu_off_ = pu_off_ = kNone;
  efb_gen_++;
  // the pass's clears on the EFB (the console's EFB has them: the game's copies cleared what they read)
  for (const PassClear& c : pass_clears_) clear_efb(c.r, c.color, c.alpha, c.depth, c.rgba, c.z);
  pass_clears_.clear();
}

// Levels 1.. of a mipmap copy of the pass, each a linear 2:1 blit (a 2x2 box filter) of the level before.
void GlBackend::pass_mipmaps(const Tex& t) {
  Ctx& x = *cur_;
  no_raster_ops();  // (the scissor test applies to blits)
  int w = t.w, h = t.h;
  for (int l = 1; l < t.levels; l++) {
    const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
    bind_read_fbo(x.fbo_read);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.id, l - 1);
    bind_draw_fbo(x.fbo_draw);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.id, l);
    glBlitFramebuffer(0, 0, w, h, 0, 0, nw, nh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    w = nw, h = nh;
  }
}

// Shutdown (gl_device.cpp, the main context current, after the EFB's textures went): whatever the slots hold - the
// pass's textures, or the EFB's while a pass was on - is deleted (each is in exactly one place), with the main
// context's framebuffer objects of the pass (the other context's go with it).
void GlBackend::destroy_pass_targets() {
  for (int which = 0; which < 2; which++) {
    free_tex(pass_targets_[which].color);
    free_tex(pass_targets_[which].depth);
  }
  free_ms(pass_ms_);
  for (GLuint& f : pass_fbo_[0])
    if (f) glDeleteFramebuffers(1, &f), f = 0;
  for (auto& row : pass_fbo_)
    for (GLuint& f : row) f = 0;
  for (auto& row : pass_fbo_serial_)
    for (uint64_t& s : row) s = 0;
  pass_clears_.clear();
  pass_on_ = false;
}

}  // namespace fzgx::render::gl

namespace fzgx::render {
Backend* create_opengl_backend() { return new gl::GlBackend(); }
}  // namespace fzgx::render
