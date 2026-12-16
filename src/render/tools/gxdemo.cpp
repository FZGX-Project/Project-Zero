// fzgx-gxdemo: windowed smoke test of the renderer (swapchain, letterboxing, resize, vsync).
// Draws a lit, fogged, rotating cube through the GX API and presents it every frame.
//
//   fzgx-gxdemo [--frames N] [--scale S] [--novsync] [--dump last.png]   (N = 0: until closed)
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "dolphin/gx.h"
#include "render.h"

namespace {

void perspective(float fovy, float aspect, float n, float f) {
  const float cot = 1.0f / std::tan(fovy * 0.5f * 3.14159265f / 180.0f);
  Mtx44 p = {};
  p[0][0] = cot / aspect;
  p[1][1] = cot;
  p[2][2] = -n / (f - n);
  p[2][3] = -(f * n) / (f - n);
  p[3][2] = -1.0f;
  GXSetProjection(p, GX_PERSPECTIVE);
}

void model_matrix(float t, Mtx m) {
  const float a = t, b = t * 0.7f;
  const float ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
  // rotation about y (a) then x (b), translated 6 units in front of the camera
  const float r[3][3] = {{ca, 0, sa}, {sa * sb, cb, -ca * sb}, {-sa * cb, sb, ca * cb}};
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) m[i][j] = r[i][j];
    m[i][3] = 0.0f;
  }
  m[2][3] = -6.0f;
}

void draw_cube() {
  static const float n[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
  static const GXColor col[6] = {{255, 64, 64, 255}, {64, 255, 64, 255}, {64, 64, 255, 255},
                                 {255, 255, 64, 255}, {64, 255, 255, 255}, {255, 64, 255, 255}};
  GXBegin(GX_QUADS, GX_VTXFMT0, 24);
  for (int f = 0; f < 6; f++) {
    // two axes spanning the face
    float u[3] = {0, 0, 0}, v[3] = {0, 0, 0};
    const int ax = n[f][0] != 0 ? 0 : (n[f][1] != 0 ? 1 : 2);
    u[(ax + 1) % 3] = 1;
    v[(ax + 2) % 3] = 1;
    const float s = n[f][ax];
    const float cu[4] = {-1, 1, 1, -1}, cv[4] = {-1, -1, 1, 1};
    for (int k = 0; k < 4; k++) {
      const int kk = s > 0 ? 3 - k : k;  // clockwise seen from outside = GX front face
      float p[3];
      for (int i = 0; i < 3; i++) p[i] = n[f][i] + u[i] * cu[kk] + v[i] * cv[kk];
      GXPosition3f32(p[0], p[1], p[2]);
      GXNormal3f32(n[f][0], n[f][1], n[f][2]);
      GXColor4u8(col[f].r, col[f].g, col[f].b, col[f].a);
    }
  }
  GXEnd();
}

}  // namespace

int main(int argc, char** argv) {
  int frames = 0, scale = 0;
  bool vsync = true;
  const char* dump = nullptr;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--scale") && i + 1 < argc) scale = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--novsync")) vsync = false;
    else if (!std::strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
  }
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window* win = SDL_CreateWindow("fzgx GX demo", 1280, 800, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
  if (!win) {
    std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
    return 1;
  }
  fzgx::render::Config cfg;
  cfg.internal_scale = scale;
  cfg.vsync = vsync;
  if (!fzgx::render::init(win, cfg)) return 1;
  static uint8_t fifo[64 * 1024];
  GXInit(fifo, sizeof fifo);
  GXSetCopyClear(GXColor{20, 24, 40, 255}, 0xFFFFFF);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_NRM, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetNumChans(1);
  GXSetNumTexGens(0);
  GXSetNumTevStages(1);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
  GXLightObj light;
  GXInitLightPos(&light, -20.0f, 30.0f, 20.0f);
  GXInitLightColor(&light, GXColor{255, 255, 255, 255});
  GXInitLightAttn(&light, 1, 0, 0, 1, 0, 0);
  GXLoadLightObjImm(&light, GX_LIGHT0);
  GXSetChanCtrl(GX_COLOR0A0, GX_TRUE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT0, GX_DF_CLAMP, GX_AF_NONE);
  GXSetChanAmbColor(GX_COLOR0A0, GXColor{50, 50, 50, 255});
  GXSetCullMode(GX_CULL_BACK);
  perspective(45.0f, 4.0f / 3.0f, 1.0f, 50.0f);
  GXSetFog(GX_FOG_PERSP_LIN, 5.0f, 9.0f, 1.0f, 50.0f, GXColor{20, 24, 40, 255});

  alignas(32) static uint8_t xfb[2][16];
  const uint64_t t0 = SDL_GetTicks();
  bool quit = false;
  int n = 0;
  while (!quit && (frames == 0 || n < frames)) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) quit = true;
      if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) fzgx::render::on_window_resized();
    }
    Mtx m, nm;
    model_matrix((float)(SDL_GetTicks() - t0) / 1000.0f, m);
    std::memcpy(nm, m, sizeof m);
    nm[2][3] = 0.0f;
    GXLoadPosMtxImm(m, GX_PNMTX0);
    GXLoadNrmMtxImm(nm, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    draw_cube();
    GXCopyDisp(xfb[n & 1], GX_TRUE);
    GXDrawDone();
    fzgx::render::present(false);
    n++;
  }
  const double secs = (double)(SDL_GetTicks() - t0) / 1000.0;
  std::printf("%d frames in %.2f s (%.1f fps), internal scale %d\n", n, secs, n / (secs > 0 ? secs : 1),
              fzgx::render::internal_scale_x100() / 100);
  if (dump) {  // last presented picture as PNG
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (fzgx::render::read_last_frame_rgba(rgba, w, h)) fzgx::render::write_png(dump, rgba.data(), w, h);
  }
  fzgx::render::shutdown();
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
