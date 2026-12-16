// The UI overlay of the OpenGL backend (render.h "UI overlay", docs/SETTINGS.md, docs/RENDERER.md "OpenGL backend"):
// Dear ImGui's draw data (the launcher, the in-game menu, the frame-rate counter) drawn into the window after the game
// picture (present_to_window), or into a texture of its own for the development dumps of UI pages
// (render_overlay_rgba).
//
// Drawn by this file, not by ImGui_ImplOpenGL3_RenderDrawData: that one reads about 25 pieces of GL state
// (glGetIntegerv / glIsEnabled, to restore them afterwards) and makes and deletes a vertex array object at every call,
// with one vendor's driver each of the two makes the driver catch up with all the work queued before: 0.6 ms a call,
// about 1.5 ms a present in races with the frame-rate counter on (0.006 ms with neither, measured on the test PC). This
// renderer reads no GL state: everything it needs goes through the backend's state cache (gl_internal.h State: program,
// vertex array, viewport, scissor, blending, culling, depth test, logic op, colour mask, texture and sampler of unit
// 0), which is therefore still right afterwards. The state this backend never changes (stencil test, primitive restart,
// polygon mode, sRGB writes, dithering off) is as ImGui's renderer sets it. It draws exactly what ImGui's renderer
// drew: ImGui's GLSL 410 program text, the ImDrawVert attributes, its blend function, projection and scissor
// rectangles, its sampler (linear, clamped to the edge: the backend's linear_clamp_ has the same parameters) and one
// glDrawElementsBaseVertex per command.
//
// Objects: one program (shared by the contexts); per context (vertex arrays are not shared, and with buffers of its own
// no context orphans a buffer another one reads) a vertex array and a vertex and an index buffer, made at the first
// draw on that context; every draw orphans both (glBufferData) and writes all draw lists into them, one after another.
// ImGui's textures (ImDrawData::Textures: the font atlas, glyphs added while the UI runs) are created, updated and
// destroyed here too, without state reads (ImGui_ImplOpenGL3_UpdateTexture reads three pieces of state each time); the
// same texture format and parameters as ImGui_ImplOpenGL3_UpdateTexture. imgui_impl_opengl3 still registers the
// renderer with ImGui (Init: the backend flags, the largest texture size; Shutdown); its own GL objects (made by its
// NewFrame) are never made.
//
// Development: FZGX_GL_IMGUI_DRAW=1 draws with ImGui's own renderer as before (pictures and times to compare with); the
// state cache is then reset after each use (reset_state), since that renderer changes GL state behind it.
#include <imgui.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "gl_internal.h"

namespace fzgx::render::gl {

namespace {

// Dear ImGui's shaders for "#version 410 core" (third_party/imgui/backends/imgui_impl_opengl3.cpp,
// ImGui_ImplOpenGL3_CreateDeviceObjects; MIT, third_party/imgui/LICENSE.txt): the same text, so the same program
constexpr const char* kUiVert =
    "#version 410 core\n"
    "layout (location = 0) in vec2 Position;\n"
    "layout (location = 1) in vec2 UV;\n"
    "layout (location = 2) in vec4 Color;\n"
    "uniform mat4 ProjMtx;\n"
    "out vec2 Frag_UV;\n"
    "out vec4 Frag_Color;\n"
    "void main()\n"
    "{\n"
    "    Frag_UV = UV;\n"
    "    Frag_Color = Color;\n"
    "    gl_Position = ProjMtx * vec4(Position.xy,0,1);\n"
    "}\n";
constexpr const char* kUiFrag =
    "#version 410 core\n"
    "in vec2 Frag_UV;\n"
    "in vec4 Frag_Color;\n"
    "uniform sampler2D Texture;\n"
    "layout (location = 0) out vec4 Out_Color;\n"
    "void main()\n"
    "{\n"
    "    Out_Color = Frag_Color * texture(Texture, Frag_UV.st);\n"
    "}\n";

constexpr GLuint kUnknownBinding = 0xFFFFFFFFu;  // the state cache's "binding not known" (gl_draw.cpp kUnknown)
constexpr GLenum kIndexType = sizeof(ImDrawIdx) == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;

// FZGX_GL_IMGUI_DRAW=1: ImGui's own OpenGL 3 renderer draws (development: comparisons)
bool imgui_draws() {
  static const bool on = [] {
    const char* e = std::getenv("FZGX_GL_IMGUI_DRAW");
    return e && *e && *e != '0';
  }();
  return on;
}

// A buffer's new size: what is needed and half as much again (fewer re-allocations while the UI grows), at least 64 KB.
size_t grown(size_t need) { return std::max<size_t>(need + need / 2, 64 * 1024); }

// Development: FZGX_GL_UI_TIMING=1 measures the CPU time of every overlay draw (draw_overlay, with the texture uploads)
// and prints the numbers of every 600 draws and of the rest when the UI's renderer shuts down (comparisons with
// FZGX_GL_IMGUI_DRAW=1).
struct UiTiming {
  bool on = false;
  std::vector<uint32_t> ns;
  UiTiming() {
    const char* e = std::getenv("FZGX_GL_UI_TIMING");
    on = e && *e && *e != '0';
  }
  void report() {
    if (!on || ns.empty()) return;
    std::vector<uint32_t> v = ns;
    std::sort(v.begin(), v.end());
    double sum = 0.0;
    for (uint32_t x : v) sum += x;
    const auto at = [&](double q) { return (double)v[std::min(v.size() - 1, (size_t)(q * (double)v.size()))] / 1e6; };
    std::fprintf(stderr,
                 "render: OpenGL: ui: %zu overlay draws (%s), ms a draw: mean %.4f, median %.4f, p90 %.4f, p99 %.4f, "
                 "max %.4f\n",
                 v.size(), imgui_draws() ? "ImGui's renderer" : "own renderer", sum / (double)v.size() / 1e6, at(0.5),
                 at(0.9), at(0.99), (double)v.back() / 1e6);
    ns.clear();
  }
};
UiTiming g_ui_timing;

struct UiTimer {  // one overlay draw's time (FZGX_GL_UI_TIMING)
  std::chrono::steady_clock::time_point t0;
  UiTimer() {
    if (g_ui_timing.on) t0 = std::chrono::steady_clock::now();
  }
  ~UiTimer() {
    if (!g_ui_timing.on) return;
    g_ui_timing.ns.push_back((uint32_t)std::min<int64_t>(
        UINT32_MAX,
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()));
    if (g_ui_timing.ns.size() >= 600) g_ui_timing.report();
  }
};

}  // namespace

bool GlBackend::overlay_init() {
  if (ui_ready_) return true;
  const Scope scope(this);
  if (!scope.ok() || !ImGui::GetCurrentContext()) return false;
  if (!ImGui_ImplOpenGL3_Init("#version 410 core")) {  // (reads the GL version and the largest texture size once)
    std::fprintf(stderr, "render: ui: the OpenGL renderer of the UI could not start\n");
    reset_state();
    return false;
  }
  if (!imgui_draws() && !ui_make_program()) {
    std::fprintf(stderr, "render: ui: the OpenGL program of the UI could not be made\n");
    ImGui_ImplOpenGL3_Shutdown();
    return false;
  }
  if (imgui_draws()) reset_state();
  ui_ready_ = true;
  return true;
}

bool GlBackend::ui_make_program() {
  const GLuint vs = compile(GL_VERTEX_SHADER, kUiVert, "", "ui.vert");
  const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, kUiFrag, "", "ui.frag") : 0;
  GLuint p = 0;
  if (vs && fs) {
    p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
      char log[2048];
      GLsizei n = 0;
      glGetProgramInfoLog(p, sizeof log, &n, log);
      std::fprintf(stderr, "render: OpenGL: program ui does not link:\n%.*s\n", (int)n, log);
      glDeleteProgram(p);
      p = 0;
    }
  }
  if (vs) glDeleteShader(vs);  // (attached shaders go with the program)
  if (fs) glDeleteShader(fs);
  if (!p) return false;
  ui_prog_ = p;
  ui_loc_proj_ = glGetUniformLocation(p, "ProjMtx");
  const GLint unit0 = 0;
  glProgramUniform1iv(p, glGetUniformLocation(p, "Texture"), 1, &unit0);
  return true;
}

// The UI's GL objects go: the program, both contexts' buffers and the current context's vertex array (the other
// context's one, empty, is used again by the next overlay_init or goes with its context). With a lost context only the
// names are forgotten.
void GlBackend::ui_free_objects() {
  const bool gl = !lost_ && cur_ != nullptr;
  if (gl && ui_prog_) {
    // (a program in use is deleted when no context uses it any more: the other context's cache forgets it)
    for (Ctx* c : {&home_, &other_})
      if (c->st.program == ui_prog_) c == cur_ ? use_program(0) : (void)(c->st.program = kUnknownBinding);
    glDeleteProgram(ui_prog_);
  }
  ui_prog_ = 0;
  ui_loc_proj_ = -1;
  for (Ctx* c : {&home_, &other_}) {
    if (gl) {
      if (c->ui_vbo) glDeleteBuffers(1, &c->ui_vbo);
      if (c->ui_ibo) glDeleteBuffers(1, &c->ui_ibo);
      if (c == cur_ && c->ui_vao) {
        if (st().vao == c->ui_vao) bind_vao(0);
        glDeleteVertexArrays(1, &c->ui_vao);
        c->ui_vao = 0;
      }
    } else {
      c->ui_vao = 0;
    }
    c->ui_vbo = c->ui_ibo = 0;
    c->ui_vbo_size = c->ui_ibo_size = 0;
  }
}

void GlBackend::overlay_shutdown() {
  overlay_ = nullptr;
  if (!ui_ready_) return;
  ui_ready_ = false;
  g_ui_timing.report();
  if (lost_) {  // the GL context was lost (its objects with it; the calls are ignored): only the names are forgotten
    ui_free_objects();
    if (ImGui::GetCurrentContext()) ImGui_ImplOpenGL3_Shutdown();
    return;
  }
  const Scope scope(this);
  if (!scope.ok()) {
    ui_free_objects();
    return;
  }
  ui_free_objects();
  if (!ImGui::GetCurrentContext()) return;  // the context is gone already: nothing can be released through it
  if (!imgui_draws()) {
    // ImGui's textures go here (the state caches forget them); imgui_impl_opengl3's shutdown then finds none left
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures)
      if (t->RefCount == 1 && t->TexID != ImTextureID_Invalid) ui_destroy_texture(t);
    ImGui_ImplOpenGL3_Shutdown();
    return;
  }
  ImGui_ImplOpenGL3_Shutdown();
  reset_state();
}

void GlBackend::overlay_new_frame() {
  if (!ui_ready_ || !imgui_draws()) return;  // (this renderer's objects exist from overlay_init on)
  const Scope scope(this);
  if (!scope.ok()) return;
  ImGui_ImplOpenGL3_NewFrame();  // (makes its objects on first use)
  reset_state();
}

// ImGui's texture requests (ImGui_ImplOpenGL3_UpdateTexture's work, through the state cache): a new texture (RGBA8,
// linear, clamped to the edge), new parts of one (the font atlas grows while the UI runs), or one no longer used.
void GlBackend::ui_update_texture(ImTextureData* tex) {
  if (tex->Status == ImTextureStatus_WantCreate) {
    IM_ASSERT(tex->TexID == ImTextureID_Invalid && tex->Format == ImTextureFormat_RGBA32);
    GLuint id = 0;
    glGenTextures(1, &id);
    bind_for_edit(id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // (rows of RGBA8 pixels: the backend's unpack alignment 4 and row length 0 read them as ImGui's 1 and 0 would)
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex->Width, tex->Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex->GetPixels());
    tex->SetTexID((ImTextureID)(intptr_t)id);
    tex->SetStatus(ImTextureStatus_OK);
  } else if (tex->Status == ImTextureStatus_WantUpdates) {
    bind_for_edit((GLuint)(intptr_t)tex->TexID);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, tex->Width);
    for (const ImTextureRect& r : tex->Updates)
      glTexSubImage2D(GL_TEXTURE_2D, 0, r.x, r.y, r.w, r.h, GL_RGBA, GL_UNSIGNED_BYTE, tex->GetPixelsAt(r.x, r.y));
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);  // (the backend's uploads read whole rows)
    tex->SetStatus(ImTextureStatus_OK);
  } else if (tex->Status == ImTextureStatus_WantDestroy && tex->UnusedFrames > 0) {
    ui_destroy_texture(tex);
  }
}

void GlBackend::ui_destroy_texture(ImTextureData* tex) {
  const GLuint id = (GLuint)(intptr_t)tex->TexID;
  if (id) {
    glDeleteTextures(1, &id);
    // GL unbinds a deleted texture in the current context only; both caches forget it (the name may be reused)
    for (Ctx* c : {&home_, &other_})
      for (GLuint& b : c->st.tex)
        if (b == id) b = kUnknownBinding;
  }
  tex->SetTexID(ImTextureID_Invalid);
  tex->SetStatus(ImTextureStatus_Destroyed);
}

// The context's vertex array and buffers, the buffers large enough for this draw's vertices and indices.
bool GlBackend::ui_ctx_objects(Ctx& c, size_t vtx_bytes, size_t idx_bytes) {
  if (!c.ui_vao) glGenVertexArrays(1, &c.ui_vao);
  if (!c.ui_vbo) {
    glGenBuffers(1, &c.ui_vbo);
    glGenBuffers(1, &c.ui_ibo);
    c.ui_vbo_size = c.ui_ibo_size = 0;
    if (!c.ui_vao || !c.ui_vbo || !c.ui_ibo) return false;
    bind_vao(c.ui_vao);
    glBindBuffer(GL_ARRAY_BUFFER, c.ui_vbo);  // (the attributes keep this buffer; nothing else reads this binding)
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), (const void*)offsetof(ImDrawVert, pos));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), (const void*)offsetof(ImDrawVert, uv));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(ImDrawVert), (const void*)offsetof(ImDrawVert, col));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, c.ui_ibo);  // (vertex array state)
  }
  if (vtx_bytes > c.ui_vbo_size) c.ui_vbo_size = grown(vtx_bytes);
  if (idx_bytes > c.ui_ibo_size) c.ui_ibo_size = grown(idx_bytes);
  return true;
}

// ImGui's render state (ImGui_ImplOpenGL3_SetupRenderState) through the state cache: blending (source alpha over, alpha
// added as one minus source alpha), no culling, depth test, logic op or colour mask, the scissor test on (set per
// command), the viewport over the whole framebuffer, the program with ImGui's orthographic projection (y down; the
// contexts' clip origin is the lower left, ImGui's default), the vertex array.
void GlBackend::ui_setup(const ImDrawData* dd, Ctx& c, int fb_w, int fb_h) {
  State& s = st();
  static const GLenum kBlendF[4] = {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
  static const GLenum kBlendEq[2] = {GL_FUNC_ADD, GL_FUNC_ADD};
  set_blend(true, kBlendF, kBlendEq);
  set_logic(false, s.logic_op);
  set_cull(false, s.cull_face);
  set_cap(GL_DEPTH_TEST, false, s.depth_test);
  set_color_mask(15);
  set_viewport(0.0f, 0.0f, (float)fb_w, (float)fb_h);
  const float L = dd->DisplayPos.x, R = dd->DisplayPos.x + dd->DisplaySize.x;
  const float T = dd->DisplayPos.y, B = dd->DisplayPos.y + dd->DisplaySize.y;
  const float proj[4][4] = {
      {2.0f / (R - L), 0.0f, 0.0f, 0.0f},
      {0.0f, 2.0f / (T - B), 0.0f, 0.0f},
      {0.0f, 0.0f, -1.0f, 0.0f},
      {(R + L) / (L - R), (T + B) / (B - T), 0.0f, 1.0f},
  };
  use_program(ui_prog_);
  glUniformMatrix4fv(ui_loc_proj_, 1, GL_FALSE, &proj[0][0]);
  bind_vao(c.ui_vao);
}

// Draws the UI into the bound draw framebuffer (its size: the draw data's display size times its framebuffer scale).
void GlBackend::draw_overlay(ImDrawData* dd) {
  if (!ui_ready_ || !dd || !dd->Valid) return;
  const UiTimer timer;
  if (imgui_draws()) {
    ImGui_ImplOpenGL3_RenderDrawData(dd);  // (new font textures are uploaded right here)
    const GLuint fbo = st().draw_fbo;
    reset_state();  // ImGui bound its own program, buffers and textures and set blending, viewport and scissor
    bind_draw_fbo(fbo);
    return;
  }
  flush_batch();  // (the plain 4.1 path: the game's draws recorded so far go before the UI)
  if (dd->Textures)
    for (ImTextureData* t : *dd->Textures)
      if (t->Status != ImTextureStatus_OK) ui_update_texture(t);
  const int fb_w = (int)(dd->DisplaySize.x * dd->FramebufferScale.x + 0.5f);
  const int fb_h = (int)(dd->DisplaySize.y * dd->FramebufferScale.y + 0.5f);
  if (fb_w <= 0 || fb_h <= 0 || dd->TotalVtxCount <= 0 || dd->TotalIdxCount <= 0 || !ui_prog_) return;
  Ctx& c = *cur_;
  const size_t vtx_bytes = (size_t)dd->TotalVtxCount * sizeof(ImDrawVert);
  const size_t idx_bytes = (size_t)dd->TotalIdxCount * sizeof(ImDrawIdx);
  if (!ui_ctx_objects(c, vtx_bytes, idx_bytes)) return;
  // the draw lists one after another into fresh storage of both buffers (orphaned: the GPU may still read the old)
  glBindBuffer(GL_COPY_WRITE_BUFFER, c.ui_vbo);
  glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)c.ui_vbo_size, nullptr, GL_STREAM_DRAW);
  size_t off = 0;
  for (const ImDrawList* dl : dd->CmdLists) {
    const size_t n = (size_t)dl->VtxBuffer.Size * sizeof(ImDrawVert);
    if (n) glBufferSubData(GL_COPY_WRITE_BUFFER, (GLintptr)off, (GLsizeiptr)n, dl->VtxBuffer.Data);
    off += n;
  }
  glBindBuffer(GL_COPY_WRITE_BUFFER, c.ui_ibo);
  glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)c.ui_ibo_size, nullptr, GL_STREAM_DRAW);
  off = 0;
  for (const ImDrawList* dl : dd->CmdLists) {
    const size_t n = (size_t)dl->IdxBuffer.Size * sizeof(ImDrawIdx);
    if (n) glBufferSubData(GL_COPY_WRITE_BUFFER, (GLintptr)off, (GLsizeiptr)n, dl->IdxBuffer.Data);
    off += n;
  }
  ui_setup(dd, c, fb_w, fb_h);
  const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
  GLuint smp = linear_clamp_;  // ImGui's default sampler: linear, clamped to the edge
  const ImVec2 clip_off = dd->DisplayPos, clip_scale = dd->FramebufferScale;
  size_t vtx_base = 0, idx_base = 0;  // the draw list's first vertex and index in the buffers
  for (const ImDrawList* dl : dd->CmdLists) {
    for (const ImDrawCmd& cmd : dl->CmdBuffer) {
      if (cmd.UserCallback) {
        if (cmd.UserCallback == pio.DrawCallback_ResetRenderState) {
          ui_setup(dd, c, fb_w, fb_h);
          smp = linear_clamp_;
        } else if (cmd.UserCallback == pio.DrawCallback_SetSamplerLinear) {
          smp = linear_clamp_;
        } else if (cmd.UserCallback == pio.DrawCallback_SetSamplerNearest) {
          smp = nearest_clamp_;
        } else if (cmd.UserCallback == pio.DrawCallback_SetSamplerFromTex) {
          smp = 0;  // the texture's own parameters
        } else {    // a callback of the program's own (none so far): it may change any GL state
          const GLuint fbo = st().draw_fbo;
          cmd.UserCallback(dl, &cmd);
          reset_state();
          bind_draw_fbo(fbo);
          ui_setup(dd, c, fb_w, fb_h);
        }
        continue;
      }
      // the clipping rectangle in framebuffer pixels (y up), as ImGui's renderer computes it
      const ImVec2 clip_min((cmd.ClipRect.x - clip_off.x) * clip_scale.x, (cmd.ClipRect.y - clip_off.y) * clip_scale.y);
      const ImVec2 clip_max((cmd.ClipRect.z - clip_off.x) * clip_scale.x, (cmd.ClipRect.w - clip_off.y) * clip_scale.y);
      if (clip_max.x <= clip_min.x || clip_max.y <= clip_min.y || cmd.ElemCount == 0) continue;
      set_scissor(true, (int)clip_min.x, (int)((float)fb_h - clip_max.y), (int)(clip_max.x - clip_min.x),
                  (int)(clip_max.y - clip_min.y));
      bind_texture(0, (GLuint)(intptr_t)cmd.GetTexID(), smp);
      glDrawElementsBaseVertex(GL_TRIANGLES, (GLsizei)cmd.ElemCount, kIndexType,
                               (const void*)(uintptr_t)((idx_base + cmd.IdxOffset) * sizeof(ImDrawIdx)),
                               (GLint)(vtx_base + cmd.VtxOffset));
    }
    vtx_base += (size_t)dl->VtxBuffer.Size;
    idx_base += (size_t)dl->IdxBuffer.Size;
  }
}

bool GlBackend::render_overlay_rgba(ImDrawData* draw_data, std::vector<uint8_t>& rgba, int& w, int& h) {
  const Scope scope(this);
  if (!scope.ok() || !ui_ready_ || !draw_data || !draw_data->Valid) return false;
  w = (int)std::lround(draw_data->DisplaySize.x * draw_data->FramebufferScale.x);
  h = (int)std::lround(draw_data->DisplaySize.y * draw_data->FramebufferScale.y);
  if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
  flush_batch();  // (the pending draws go out before the overlay's)
  Tex t = make_tex(w, h, 1, GL_RGBA8);
  if (!t.id) return false;
  Ctx& c = *cur_;
  bind_draw_fbo(c.fbo_draw);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.id, 0);
  no_raster_ops();
  set_color_mask(15);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  draw_overlay(draw_data);
  // ImGui draws with y up (GL's lower-left origin): glReadPixels returns the picture's bottom row first
  std::vector<uint8_t> rows((size_t)w * h * 4);
  bind_read_fbo(c.fbo_read);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.id, 0);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rows.data());
  free_tex(t);
  rgba.resize(rows.size());
  for (int y = 0; y < h; y++) std::memcpy(&rgba[(size_t)y * w * 4], &rows[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);
  for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
  return true;
}

}  // namespace fzgx::render::gl
