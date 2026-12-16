// test_gx_scene --alpha-rules (0.8.1): two rules of the EFB's alpha that the console follows.
// Included by test_gx_scene.cpp at the end of its helpers (it uses them); not compiled on its own. Run only with that
// switch, so the default scenes' pictures and summary (tools/render/vk_guard.py compares them) stay as they were. With
// "--opengl" on OpenGL (FZGX_GL_PLAIN41=1: the plain 4.1 path).
//
// - Constant destination alpha (docs/RENDERER.md "Constant destination alpha", P-860): with GXSetDstAlpha(GX_TRUE, a)
//   every pixel a draw writes gets the alpha a, whatever its own alpha and the blending (also where the draw is fully
//   transparent), while its colour is still blended with the TEV's alpha and the alpha test still tests the TEV's alpha;
//   a later draw blended with the EFB's alpha (GX_BL_INVDSTALPHA / GX_BL_DSTALPHA, as the machines' shadows) then sees
//   the constant; also a draw with a z texture (the -DZTEX -DDUAL_SRC shader variant), which still writes its depth.
//   Before 0.8.1 the EFB got the TEV's alpha times the constant. That is still the fallback of Vulkan without the
//   dualSrcBlend feature (render::device_info().dual_source_blend false; FZGX_VK_NO_DUAL_SRC=1 forces it on any GPU,
//   ctest render_gx_scene_alpha_rules_no_dual_src): then the expectations are the approximation's.
// - With "--msaa N" / "--ssaa N" the same scenes run with edge smoothing (the quads' inner pixels keep their values).
// - Copies to RGB5A3 (docs/RENDERER.md "Copies to RGB5A3"): an EFB alpha of 0xE0..0xFF makes the
//   opaque texel (5-bit colour, sampled as alpha 255), below it 4-bit colour and a 3-bit alpha; checked on the copy's
//   GPU texture (drawn over a background) and on its bytes read back (GXPortCopyToMemory). Before 0.8.1 only alpha 255
//   was opaque.

alignas(32) uint8_t g_rgb5a3_gpu[640 * 8 * 2];  // RGB5A3 copy kept on the GPU (sampled by a draw)
alignas(32) uint8_t g_rgb5a3_mem[640 * 8 * 2];  // RGB5A3 copy read back into memory

// EFB pixel (x, y) as RGBA (GXPeekARGB).
void peek_rgba(int x, int y, int out[4]) {
  u32 v = 0;
  GXPeekARGB((u16)x, (u16)y, &v);
  out[0] = (int)((v >> 16) & 255), out[1] = (int)((v >> 8) & 255), out[2] = (int)(v & 255), out[3] = (int)(v >> 24);
}

void expect_efb(int x, int y, int r, int g, int b, int a, int tol, const char* what) {
  checks++;
  int c[4];
  peek_rgba(x, y, c);
  const int want[4] = {r, g, b, a};
  for (int i = 0; i < 4; i++) {
    if (want[i] >= 0 && std::abs(c[i] - want[i]) > tol) {
      std::fprintf(stderr, "[%s] %s: EFB (%d,%d) = (%d,%d,%d,%d), expected (%d,%d,%d,%d) +- %d\n", g_scene.c_str(), what,
                   x, y, c[0], c[1], c[2], c[3], r, g, b, a, tol);
      failures++;
      return;
    }
  }
}

int lerp_px(int src, int dst, int a) { return (int)std::lround((src * a + dst * (255 - a)) / 255.0); }

bool g_dual_src = true;  // constant destination alpha exact (dual-source blending); false: the fallback's product

// The EFB alpha a draw with constant destination alpha k and TEV alpha tev_a leaves: k, or (the fallback) tev_a * k.
int dst_alpha(int tev_a, int k) { return g_dual_src ? k : (int)std::lround(tev_a * k / 255.0); }

void run_dst_alpha_scene() {
  begin_scene("alpha_rules_dst_alpha");  // (cleared to 10, 20, 30, alpha 255)
  ortho_2d();
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  // A: translucent red over the background, blended with its alpha 64, constant alpha 0xFF
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
  GXSetDstAlpha(GX_TRUE, 0xFF);
  quad(0, 0, 100, 100, 0.0f, GXColor{255, 0, 0, 64});
  // B: fully transparent green, constant alpha 0x80: the colour stays, the alpha becomes 0x80
  GXSetDstAlpha(GX_TRUE, 0x80);
  quad(100, 0, 200, 100, 0.0f, GXColor{0, 255, 0, 0});
  // C: blue without blending, alpha 32, constant alpha 0xC0
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  GXSetDstAlpha(GX_TRUE, 0xC0);
  quad(200, 0, 300, 100, 0.0f, GXColor{0, 0, 255, 32});
  // D: white blended with alpha 128, no constant alpha: the alpha is blended too (128 * 128 + 255 * 127) / 255
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
  GXSetDstAlpha(GX_FALSE, 0);
  quad(300, 0, 400, 100, 0.0f, GXColor{255, 255, 255, 128});
  // E: subtract with constant alpha 0x40: colour = background - source, alpha = 0x40
  GXSetBlendMode(GX_BM_SUBTRACT, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
  GXSetDstAlpha(GX_TRUE, 0x40);
  quad(400, 0, 500, 100, 0.0f, GXColor{5, 5, 5, 200});
  // F: alpha test on the TEV's alpha (64 is not greater than 100: nothing written), constant alpha 0x10
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
  GXSetDstAlpha(GX_TRUE, 0x10);
  GXSetAlphaCompare(GX_GREATER, 100, GX_AOP_AND, GX_ALWAYS, 0);
  quad(500, 0, 600, 100, 0.0f, GXColor{255, 255, 0, 64});
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  // G: cyan blended with alpha 128 and a z texture (Z8 texels 0x80, replace, bias 0x800000), constant alpha 0x60
  alignas(32) static uint8_t z8[32];
  std::memset(z8, 0x80, sizeof z8);
  GXTexObj zt;
  GXInitTexObj(&zt, z8, 8, 4, GX_TF_Z8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&zt, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  vtx_pos_clr_tex(true);
  textured_tev(&zt);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);  // (the colour from the vertices; the stage's texture is the z texture)
  GXSetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
  GXSetZTexture(GX_ZT_REPLACE, GX_TF_Z8, 0x800000);
  GXSetDstAlpha(GX_TRUE, 0x60);
  quad(600, 0, 640, 100, 0.0f, GXColor{0, 255, 255, 128}, true);
  GXSetZTexture(GX_ZT_DISABLE, GX_TF_Z8, 0);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetDstAlpha(GX_FALSE, 0);

  expect_efb(50, 50, lerp_px(255, 10, 64), lerp_px(0, 20, 64), lerp_px(0, 30, 64), dst_alpha(64, 255), 2,
             "A: colour blended by the TEV alpha, alpha = the constant 0xFF");
  expect_efb(150, 50, 10, 20, 30, dst_alpha(0, 0x80), 2,
             "B: transparent pixel keeps the colour, alpha = the constant 0x80");
  expect_efb(250, 50, 0, 0, 255, dst_alpha(32, 0xC0), 2, "C: no blending, alpha = the constant 0xC0");
  expect_efb(350, 50, lerp_px(255, 10, 128), lerp_px(255, 20, 128), lerp_px(255, 30, 128), lerp_px(128, 255, 128), 2,
             "D: no constant alpha: the alpha is blended as the colour");
  expect_efb(450, 50, 5, 15, 25, dst_alpha(200, 0x40), 2, "E: subtract, alpha = the constant 0x40");
  expect_efb(550, 50, 10, 20, 30, 255, 2, "F: the alpha test tests the TEV's alpha (nothing written)");
  expect_efb(620, 50, lerp_px(0, 10, 128), lerp_px(255, 20, 128), lerp_px(255, 30, 128), dst_alpha(128, 0x60), 2,
             "G: z texture: colour blended by the TEV alpha, alpha = the constant 0x60");
  u32 gz = 0;
  GXPeekZ(620, 50, &gz);
  checks++;
  if (std::abs((int)gz - 0x800080) > 2) {
    std::fprintf(stderr, "[%s] G: depth 0x%06x, expected the z texture's 0x800080\n", g_scene.c_str(), (unsigned)gz);
    failures++;
  }

  // the machines' shadow: black blended with the EFB's alpha (INVDSTALPHA, DSTALPHA), over A..F
  GXSetBlendMode(GX_BM_BLEND, GX_BL_INVDSTALPHA, GX_BL_DSTALPHA, GX_LO_CLEAR);
  GXSetAlphaUpdate(GX_FALSE);
  quad(0, 0, 600, 100, 0.0f, GXColor{0, 0, 0, 255});
  GXSetAlphaUpdate(GX_TRUE);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  // (with the fallback the EFB alphas are the products 64, 0 and 24, so the shadow darkens A, B and C)
  const int a_a = dst_alpha(64, 255), a_b = dst_alpha(0, 0x80), a_c = dst_alpha(32, 0xC0);
  const int c_r = lerp_px(255, 10, 64), c_g = lerp_px(0, 20, 64), c_b = lerp_px(0, 30, 64);
  expect_efb(50, 50, lerp_px(c_r, 0, a_a), lerp_px(c_g, 0, a_a), lerp_px(c_b, 0, a_a), a_a, 2,
             "shadow over A (alpha 0xFF): unchanged");
  expect_efb(150, 50, lerp_px(10, 0, a_b), lerp_px(20, 0, a_b), lerp_px(30, 0, a_b), a_b, 2,
             "shadow over B (alpha 0x80): half of the colour");
  expect_efb(250, 50, 0, 0, lerp_px(255, 0, a_c), a_c, 2, "shadow over C (alpha 0xC0): 3/4 of the colour");
  finish_frame();
  expect(50, 50, lerp_px(c_r, 0, a_a), lerp_px(c_g, 0, a_a), lerp_px(c_b, 0, a_a), 2, "the picture shows A");
  expect(150, 50, lerp_px(10, 0, a_b), lerp_px(20, 0, a_b), lerp_px(30, 0, a_b), 2, "the picture shows B shadowed");
}

// The alphas of the eight columns (80 native pixels each) and the colour of the RGB5A3 scene.
constexpr int kAlphas[8] = {255, 254, 236, 224, 223, 192, 96, 0};
constexpr int kR = 200, kG = 100, kB = 50;

// The GX bit expansions (texdecode.h)
int expand3_(int v) { return (v << 5) | (v << 2) | (v >> 1); }
int expand4_(int v) { return (v << 4) | v; }
int expand5_(int v) { return (v << 3) | (v >> 2); }

int nearest_level(int v, int levels) { return (v * levels + 127) / 255; }  // (copy.frag's q(), texencode's toN)

// RGB5A3 texel (x, y) of a tiled image `w` texels wide (blocks of 4 x 4 texels, big-endian).
int rgb5a3_texel(const uint8_t* b, int w, int x, int y) {
  const uint8_t* p = b + ((y / 4) * ((w + 3) / 4) + x / 4) * 32 + ((y % 4) * 4 + x % 4) * 2;
  return (p[0] << 8) | p[1];
}

void draw_alpha_columns() {
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  GXSetDstAlpha(GX_FALSE, 0);
  for (int i = 0; i < 8; i++)
    quad((float)(i * 80), 0, (float)(i * 80 + 80), 8, 0.0f, GXColor{kR, kG, kB, (uint8_t)kAlphas[i]});
}

void copy_columns(void* dest) {
  GXSetTexCopySrc(0, 0, 640, 8);
  GXSetTexCopyDst(640, 8, GX_TF_RGB5A3, GX_FALSE);
  GXCopyTex(dest, GX_FALSE);
}

void run_rgb5a3_scene() {
  begin_scene("alpha_rules_rgb5a3");
  ortho_2d();
  draw_alpha_columns();
  for (int i = 0; i < 8; i++) expect_efb(i * 80 + 40, 4, kR, kG, kB, kAlphas[i], 1, "the column's EFB alpha");
  // the copy kept on the GPU, drawn over the background below (blended with the texel's alpha)
  copy_columns(g_rgb5a3_gpu);
  GXTexObj t;
  GXInitTexObj(&t, g_rgb5a3_gpu, 640, 8, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&t, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
  vtx_pos_clr_tex(true);
  textured_tev(&t);
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
  quad(0, 100, 640, 108, 0.0f, GXColor{255, 255, 255, 255}, true);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  for (int i = 0; i < 8; i++) {
    const int a = kAlphas[i];
    int r, g, b, sa;
    if (a >= 0xE0) {
      r = expand5_(nearest_level(kR, 31)), g = expand5_(nearest_level(kG, 31));
      b = expand5_(nearest_level(kB, 31)), sa = 255;
    } else {
      r = expand4_(nearest_level(kR, 15)), g = expand4_(nearest_level(kG, 15));
      b = expand4_(nearest_level(kB, 15)), sa = expand3_(nearest_level(a, 7));
    }
    char what[96];
    std::snprintf(what, sizeof what, "alpha %d: the GPU copy samples as %s", a, a >= 0xE0 ? "opaque RGB555" : "RGB4A3");
    expect_efb(i * 80 + 40, 104, lerp_px(r, 10, sa), lerp_px(g, 20, sa), lerp_px(b, 30, sa), -1, 2, what);
  }
  // the same copy read back into memory: the texels' bits
  std::memset(g_rgb5a3_mem, 0xA5, sizeof g_rgb5a3_mem);  // (before the copy: memory written after it drops it)
  copy_columns(g_rgb5a3_mem);
  check(GXPortCopyToMemory(g_rgb5a3_mem, sizeof g_rgb5a3_mem) == GX_TRUE, "the RGB5A3 copy is read back");
  for (int i = 0; i < 8; i++) {
    const int a = kAlphas[i];
    const int v = rgb5a3_texel(g_rgb5a3_mem, 640, i * 80 + 40, 4);
    int want;
    if (a >= 0xE0)
      want = 0x8000 | (nearest_level(kR, 31) << 10) | (nearest_level(kG, 31) << 5) | nearest_level(kB, 31);
    else
      want = (nearest_level(a, 7) << 12) | (nearest_level(kR, 15) << 8) | (nearest_level(kG, 15) << 4) |
             nearest_level(kB, 15);
    checks++;
    if (v != want) {
      std::fprintf(stderr, "[%s] alpha %d: read-back texel 0x%04x, expected 0x%04x\n", g_scene.c_str(), a, v, want);
      failures++;
    }
  }
  finish_frame();
}

int run_alpha_rule_scenes() {
  const render::DeviceInfo dev = render::device_info();
  g_dual_src = dev.dual_source_blend;
  const char* no_dual = std::getenv("FZGX_VK_NO_DUAL_SRC");
  const bool forced_off = no_dual && no_dual[0] && no_dual[0] != '0' && dev.backend == "Vulkan";
  std::printf("constant destination alpha: %s\n",
              g_dual_src ? "dual-source blending" : "the fallback (the TEV's alpha times the constant)");
  if (forced_off) check(!g_dual_src, "FZGX_VK_NO_DUAL_SRC=1: the Vulkan device has no dual-source blending");
  if (dev.backend == "OpenGL") check(g_dual_src, "OpenGL: dual-source blending");
  if (g_samples > 1) {
    std::printf("edge smoothing: %d samples%s\n", render::edge_samples(),
                render::edge_sample_shading() ? ", every sample shaded" : "");
    check(render::edge_samples() > 1 && render::edge_samples() <= g_samples, "edge smoothing in use");
    check(render::edge_sample_shading() == g_ssaa, "sample shading as asked for");
  }
  GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);  // (the EFB has alpha, as in the game)
  GXSetDither(GX_FALSE);
  run_dst_alpha_scene();
  run_rgb5a3_scene();
  GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
  return 0;
}
