// test_gx_scene --shadow (0.4.0; docs/RENDERER.md "Shadow pass"): the shadow quality's pass (gx.h GXPortPassBegin /
// GXPortPassEnd, render.h set_shadow_quality). Included by test_gx_scene.cpp at the end of its helpers (it uses them);
// not compiled on its own.
//
// The scene does what the game does (shadowmap.c car_shadow_prerender, phys.c phys_shadow_pre_render): between the
// pass markers it clears a corner of the EFB with a texture copy, draws a silhouette there and copies the corner,
// 2x2 box-filtered, into a 64 x 64 I4 texture; then it draws that texture magnified (point-sampled: the texel grid is
// visible), minified (linear) and alpha-tested as the game's shadow is drawn. A second pass (the boulders' kind) draws
// with the logic op INV into a 160 x 112 view copied as RGBA8 and drawn at twice its size. Checked:
// - normal quality: the picture of a run without the markers, byte for byte;
// - high and very high: the picture outside the drawn textures (the corner the passes drew in too) equals normal; the
//   magnified texture has 2x / 4x the texels (its texel edges on a 2 / 1 picture pixel grid instead of 4); the
//   minified stripes are even (the renderer-made detail levels) where normal aliases them; the INV pass keeps its
//   colours;
// - very high at the internal resolution 6: the texture capped at 1024 texels (2x instead of 4x);
// with "--msaa N" / "--ssaa N" (the pass stays single-sampled) and "--wide" (EFB pixels wider than tall) as well.

alignas(32) uint8_t g_shadow_tri[64 * 64 / 2];     // I4 64 x 64: a triangle silhouette
alignas(32) uint8_t g_shadow_stripes[64 * 64 / 2];  // I4 64 x 64: vertical stripes, 2 native pixels wide
alignas(32) uint8_t g_rock_view[160 * 112 * 4];     // RGBA8 160 x 112: the INV pass

// ortho_2d for a viewport of w x h native pixels
void ortho_view(float w, float h) {
  Mtx44 m = {};
  m[0][0] = 2.0f / w;
  m[0][3] = -1.0f;
  m[1][1] = -2.0f / h;
  m[1][3] = 1.0f;
  m[2][2] = -1.0f;
  m[2][3] = -1.0f;
  m[3][3] = 1.0f;
  GXSetProjection(m, GX_ORTHOGRAPHIC);
}

void restore_screen() {
  GXSetCopyClear(GXColor{10, 20, 30, 255}, 0xFFFFFF);
  ortho_2d();
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
}

// A machine's shadow texture, as car_shadow_prerender: `stripes` = vertical stripes, else the triangle x > y.
void shadow_prerender(void* dest, bool stripes, bool markers) {
  if (markers) GXPortPassBegin(GX_PORT_PASS_CAR_SHADOW);
  ortho_view(128, 128);
  GXSetViewport(0, 0, 128, 128, 0, 1);
  GXSetScissor(0, 0, 128, 128);
  GXSetTexCopySrc(0, 0, 128, 128);
  GXSetTexCopyDst(64, 64, GX_TF_I4, GX_TRUE);
  GXSetCopyClear(GXColor{0, 0, 0, 0}, 0xFFFFFF);
  GXCopyTex(dest, GX_TRUE);  // (clears the corner)
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
  const GXColor white{255, 255, 255, 255};
  if (stripes) {
    for (int x = 0; x < 128; x += 4) quad((float)x, 0, (float)x + 2, 128, -0.5f, white);
  } else {
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition3f32(0, 0, -0.5f), GXColor4u8(255, 255, 255, 255);
    GXPosition3f32(128, 0, -0.5f), GXColor4u8(255, 255, 255, 255);
    GXPosition3f32(128, 128, -0.5f), GXColor4u8(255, 255, 255, 255);
    GXEnd();
  }
  GXCopyTex(dest, GX_TRUE);
  GXInvalidateTexAll();
  if (markers) GXPortPassEnd();
  GXSetViewport(0, 0, 640, 480, 0, 1);
  GXSetScissor(0, 0, 640, 480);
  restore_screen();
}

// The boulders' kind of pass: a 160 x 112 view, a coloured quad and a logic-op INV quad over part of it, copied
// (RGBA8).
void rock_prerender(bool markers) {
  if (markers) GXPortPassBegin(GX_PORT_PASS_ROCK_SHADOW);
  ortho_view(160, 112);
  GXSetViewport(0, 0, 160, 112, 0, 1);
  GXSetScissor(0, 0, 160, 112);
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  quad(0, 0, 160, 112, 0.0f, GXColor{200, 100, 50, 255});
  GXSetBlendMode(GX_BM_LOGIC, GX_BL_ONE, GX_BL_ZERO, GX_LO_INV);
  quad(40, 28, 120, 84, 0.0f, GXColor{0, 0, 0, 255});
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
  GXSetTexCopySrc(0, 0, 160, 112);
  GXSetTexCopyDst(160, 112, GX_TF_RGBA8, GX_FALSE);
  GXSetCopyClear(GXColor{0, 0, 0, 0}, 0xFFFFFF);
  GXCopyTex(g_rock_view, GX_TRUE);
  GXInvalidateTexAll();
  if (markers) GXPortPassEnd();
  GXSetViewport(0, 0, 640, 480, 0, 1);
  GXSetScissor(0, 0, 640, 480);
  restore_screen();
}

// The scene (native positions): a red background, the passes in the corner, then
//  Q1 (200,40)-(456,296)   the triangle shadow magnified 4x, point-sampled
//  Q2 (480,40)-(504,64)    the stripes minified (64 texels into 24 pixels), linear
//  Q3 (480,100)-(608,228)  the triangle alpha-tested (> 79) in black over the background, linear (as the game)
//  Q4 (0,240)-(320,464)    the INV pass's view at twice its size, linear (as the game's sprite)
void shadow_scene(const char* name, bool markers) {
  begin_scene(name);
  restore_screen();
  vtx_pos_clr_tex(false);
  color_only_tev();
  quad(0, 0, 640, 480, 0.0f, GXColor{220, 40, 40, 255});
  shadow_prerender(g_shadow_tri, false, markers);
  shadow_prerender(g_shadow_stripes, true, markers);
  rock_prerender(markers);
  vtx_pos_clr_tex(true);
  const GXColor white{255, 255, 255, 255};
  GXTexObj tri_near, tri_lin, stripes, rock;
  GXInitTexObj(&tri_near, g_shadow_tri, 64, 64, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&tri_near, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  GXInitTexObj(&tri_lin, g_shadow_tri, 64, 64, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&tri_lin, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  GXInitTexObj(&stripes, g_shadow_stripes, 64, 64, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&stripes, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  GXInitTexObj(&rock, g_rock_view, 160, 112, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&rock, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  textured_tev(&tri_near);
  quad(200, 40, 456, 296, 0.0f, white, true);  // Q1
  textured_tev(&stripes);
  quad(480, 40, 504, 64, 0.0f, white, true);  // Q2
  textured_tev(&rock);
  quad(0, 240, 320, 464, 0.0f, white, true);  // Q4
  // Q3: black where the texture's alpha (its intensity) is above 79, as the game's shadow quad
  textured_tev(&tri_lin);
  GXSetTevOp(GX_TEVSTAGE0, GX_MODULATE);
  GXSetAlphaCompare(GX_GREATER, 79, GX_AOP_AND, GX_ALWAYS, 0);
  quad(480, 100, 608, 228, 0.0f, GXColor{0, 0, 0, 255}, true);
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  finish_frame();
}

// Every picture pixel outside Q1..Q4 equal in two pictures.
bool same_outside_quads(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  if (a.size() != b.size() || a.empty()) return false;
  const int q[4][4] = {{200, 40, 456, 296}, {480, 40, 504, 64}, {480, 100, 608, 228}, {0, 240, 320, 464}};
  for (int y = 0; y < g_h; y++)
    for (int x = 0; x < g_w; x++) {
      const int nx = x / g_scale_x, ny = y / g_scale;
      bool inside = false;
      for (const auto& r : q) inside = inside || (nx >= r[0] && nx < r[2] && ny >= r[1] && ny < r[3]);
      if (!inside && std::memcmp(&a[((size_t)y * g_w + x) * 4], &b[((size_t)y * g_w + x) * 4], 3) != 0) return false;
    }
  return true;
}

// Q1's texel grid: for each picture row inside it, where the first lit pixel is (from the quad's left edge, in picture
// pixels); `step` = the largest power of two (at most 8) every such position is a multiple of.
int q1_grid_step() {
  int all = 0;  // OR of every position
  int rows = 0;
  for (int y = 44 * g_scale; y < 292 * g_scale; y++) {
    for (int x = 200 * g_scale_x; x < 456 * g_scale_x; x++) {
      if (g_img[((size_t)y * g_w + x) * 4] > 128) {
        all |= x - 200 * g_scale_x;
        rows++;
        break;
      }
    }
  }
  int step = 8;
  while (step > 1 && (all & (step - 1))) step /= 2;
  return rows > 100 ? step : -1;
}

// Q2's spread: the largest minus the smallest value of its inner pixels (the stripes minified).
int q2_spread() {
  int lo = 255, hi = 0;
  for (int y = 44 * g_scale; y < 60 * g_scale; y++)
    for (int x = 484 * g_scale_x; x < 500 * g_scale_x; x++) {
      const int v = g_img[((size_t)y * g_w + x) * 4];
      lo = std::min(lo, v), hi = std::max(hi, v);
    }
  return hi - lo;
}

int run_shadow_scenes() {
  render::set_copy_filter(false);  // (the display copy's vertical filter would blend picture rows)
  restore_screen();
  // normal quality: the markers change nothing
  render::set_shadow_quality(1);
  shadow_scene("shadow_none", false);
  const std::vector<uint8_t> none = g_img;
  shadow_scene("shadow_normal", true);
  const std::vector<uint8_t> normal = g_img;
  check(normal == none, "normal: the pass markers change nothing (byte for byte)");
  // the texel grid of the picture: 4 picture pixels a texel (256 native pixels for 64 texels at any scale)
  check(q1_grid_step() == 4, "normal: the magnified shadow texture has 64 texels a side (texel edges every 4 pixels)");
  const int spread_normal = q2_spread();
  std::printf("normal: minified stripes spread %d\n", spread_normal);
  // (supersampling shades every sample: the minified texture aliases less there already)
  if (!g_ssaa) check(spread_normal > 60, "normal: the minified stripes alias (no detail levels)");
  // the stripes' period is a power of two of texels (so that each detail level evens it out) only with square EFB
  // pixels; with the wider EFB (--wide) the levels even it out only partly
  const bool square = g_scale_x == g_scale;
  expect(100, 380, 55, 155, 205, 2, "normal: the INV pass inverted the colour");
  expect(20, 250, 200, 100, 50, 2, "normal: outside the INV quad");
  expect(560, 300, 220, 40, 40, 0, "the background");

  render::set_shadow_quality(2);
  shadow_scene("shadow_high", true);
  const std::vector<uint8_t> high = g_img;
  check(same_outside_quads(high, normal), "high: nothing outside the shadow textures changed (also the corner)");
  check(high != normal, "high: the shadow textures changed");
  check(q1_grid_step() == 2, "high: the shadow texture has 2x the texels (edges every 2 pixels)");
  const int spread_high = q2_spread();
  std::printf("high: minified stripes spread %d\n", spread_high);
  if (square)
    check(spread_high < 30, "high: the minified stripes are even (renderer-made detail levels)");
  else
    check(spread_high < spread_normal * 2 / 3, "high: the minified stripes evener (renderer-made detail levels)");
  expect(100, 380, 55, 155, 205, 2, "high: the INV pass inverted the colour (at 2x)");
  expect(20, 250, 200, 100, 50, 2, "high: outside the INV quad");

  render::set_shadow_quality(4);
  shadow_scene("shadow_very_high", true);
  const std::vector<uint8_t> very_high = g_img;
  check(same_outside_quads(very_high, normal), "very high: nothing outside the shadow textures changed");
  check(q1_grid_step() == 1, "very high: the shadow texture has 4x the texels (edges on every pixel)");
  const int spread_very_high = q2_spread();
  if (square)
    check(spread_very_high < 30, "very high: the minified stripes are even");
  else
    check(spread_very_high < spread_normal * 2 / 3, "very high: the minified stripes evener");
  expect(100, 380, 55, 155, 205, 2, "very high: the INV pass inverted the colour (the boulders' pass: 2x)");

  // back to normal: the normal picture again
  render::set_shadow_quality(1);
  shadow_scene("shadow_normal_again", true);
  check(g_img == normal, "normal again: the same picture");

  // the cap: at the internal resolution 6 the shadow texture (64 x 6 x mult) stays at most 1024 texels - very high
  // makes it 2x (768), not 4x (1536): edges every 2 picture pixels as high, not every pixel
  if (g_scale_x == 1 && g_samples <= 4) {
    render::set_internal_scale(6);
    g_scale = g_scale_x = 6;
    render::set_shadow_quality(4);
    shadow_scene("shadow_very_high_scale6", true);
    check(q1_grid_step() == 2, "very high at 6x: the shadow texture capped at 1024 texels (2x, not 4x)");
    render::set_shadow_quality(1);
    shadow_scene("shadow_normal_scale6", true);
    check(q1_grid_step() == 4, "normal at 6x: 4 picture pixels a texel");
    render::set_internal_scale(1);
    g_scale = g_scale_x = 1;
  }
  render::set_shadow_quality(1);
  render::set_copy_filter(true);
  return 0;
}
