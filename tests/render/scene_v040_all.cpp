// test_gx_scene --v040-all (0.4.0; docs/RENDERER.md "Texture options", "Shadow pass", "The window's picture (0.4.0)",
// "Console colours (0.4.0)"): every 0.4.0 option of the renderer at once, in one scene with the texture options'
// quads, the shadow passes' textures (a machine's at 4x, the boulders' at 2x), a flat grey area for the console's
// colours and a ground plane at a grazing angle for anisotropic filtering, then the window's picture with its three
// options. ctest runs it with edge smoothing and post-process smoothing on as well ("--msaa 4 --post smaa":
// render_gx_scene_v040_all, _gl, _gl_plain41). Included by test_gx_scene.cpp after the other 0.4.0 scenes (it uses
// their helpers); not compiled on its own.
//
// Checked, with the options of two sets ("nearest": Nearest, sharpness +4, 16x, shadows very high, console colours,
// area + sharpening 60 % + brightness +20; "bilinear": Bilinear, sharpness -4, 16x, shadows high, console colours,
// sharp + sharpening 100 % + brightness -20):
// - each option still does what it does alone: whole texels (Nearest), one detail level (Bilinear), the level moved by
//   sharpness, more of the finest levels with 16x than 1x on the grazing plane (when the GPU offers it), the shadow
//   pass changing only the shadow textures, the console's dither pattern on the flat grey, the window's picture
//   another one with its black bars;
// - the same options twice give the same pictures, byte for byte;
// - every option back at its default gives the picture of before any option, byte for byte (the game picture and the
//   window's picture).

// The scene (native positions): grey 129 everywhere, then
//  the shadow scene's Q1 (200,40)-(456,296), Q2 (480,40)-(504,64), Q3 (480,100)-(608,228), Q4 (0,240)-(320,464);
//  the texture scene's A (0,0)-(64,64), B (80,0)-(180,100), C (200..312, 0..32);
//  the grazing ground plane in the viewport (330,300)-(640,480);
//  the flat grey checked for the console's colours: (524,254)-(532,262).
void v040_all_scene(const char* name) {
  begin_scene(name);
  restore_screen();
  vtx_pos_clr_tex(false);
  color_only_tev();
  quad(0, 0, 640, 480, 0.0f, GXColor{129, 129, 129, 255});
  shadow_prerender(g_shadow_tri, false, true);
  shadow_prerender(g_shadow_stripes, true, true);
  rock_prerender(true);

  // the shadow textures, drawn as the shadow scene draws them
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
  textured_tev(&tri_lin);
  GXSetTevOp(GX_TEVSTAGE0, GX_MODULATE);
  GXSetAlphaCompare(GX_GREATER, 79, GX_AOP_AND, GX_ALWAYS, 0);
  quad(480, 100, 608, 228, 0.0f, GXColor{0, 0, 0, 255}, true);  // Q3
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);

  // the texture options' quads (3D draws), as the texture scene's A, B and C
  GXTexObj checker, lin_levels, near_levels;
  init_tex(&checker, g_tex_checker, 4, 4, false, GX_LINEAR, GX_LINEAR, 0);
  init_tex(&lin_levels, g_tex_lvl, 4, 4, true, GX_LIN_MIP_LIN, GX_LINEAR, 2);
  init_tex(&near_levels, g_tex_lvl, 4, 4, true, GX_NEAR_MIP_NEAR, GX_NEAR, 2);
  persp_screen();
  textured_tev(&checker);
  quad(0, 0, 64, 64, -1.0f, white, true);  // A
  textured_tev(&lin_levels);
  // (detail level 0.25, not the texture scene's 0.4: a quarter level away from where the nearest level changes, also
  // after a sharpness of +-4)
  const float r025 = 100.0f * std::pow(2.0f, 0.25f) / 4.0f;  // 2^0.25 texels a pixel: detail level 0.25
  quad(80, 0, 180, 100, -1.0f, white, true, 0, 0, r025, r025);  // B
  textured_tev(&near_levels);
  quad(200, 0, 232, 32, -1.0f, white, true, 0, 0, 8, 8);    // C: 1 texel a pixel
  quad(240, 0, 272, 32, -1.0f, white, true, 0, 0, 16, 16);  //    2
  quad(280, 0, 312, 32, -1.0f, white, true, 0, 0, 32, 32);  //    4

  // the ground plane at a grazing angle in its own viewport (as the texture scene's ground_fine_pixels): the last 3D
  // draw before the 2D projection of restore_screen, it keeps the texture options of a 3D draw (gx_state.cpp
  // GXSetProjectionv ends the pending batch before the projection type changes)
  GXSetViewport(330, 300, 310, 180, 0, 1);
  GXSetScissor(330, 300, 310, 180);
  const float n = 1.0f, f = 200.0f, cot = 1.0f / std::tan(30.0f * 3.14159265f / 180.0f);
  Mtx44 p = {};
  p[0][0] = cot / (310.0f / 180.0f);
  p[1][1] = cot;
  p[2][2] = -n / (f - n);
  p[2][3] = -(f * n) / (f - n);
  p[3][2] = -1.0f;
  GXSetProjection(p, GX_PERSPECTIVE);
  GXTexObj ground;
  GXInitTexObj(&ground, g_tex_ground, 8, 8, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, GX_TRUE);
  GXInitTexObjLOD(&ground, GX_LIN_MIP_NEAR, GX_LINEAR, 0, 3, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
  textured_tev(&ground);
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  const float xs[4] = {-6, 6, 6, -6}, zs[4] = {-1.2f, -1.2f, -150, -150}, ss[4] = {0, 24, 24, 0},
              ts[4] = {0, 0, 300, 300};
  for (int i = 0; i < 4; i++) {
    GXPosition3f32(xs[i], -1.0f, zs[i]);
    GXColor4u8(255, 255, 255, 255);
    GXTexCoord2f32(ss[i], ts[i]);
  }
  GXEnd();
  restore_screen();  // (the full viewport and scissor again)
  finish_frame();
}

// The ground plane's pixels of its two finest detail levels (red, green), and of any level (`plane`).
int v040_ground_fine(int& plane) {
  int fine = 0;
  plane = 0;
  for (int y = 300 * g_scale; y < 480 * g_scale && y < g_h; y++)
    for (int x = 330 * g_scale_x; x < 640 * g_scale_x && x < g_w; x++) {
      const int l = level_of(&g_img[((size_t)y * g_w + x) * 4]);
      if (l < 0) continue;  // the grey around it
      plane++;
      fine += l == 0 || l == 1;
    }
  return fine;
}

// Every picture pixel outside the shadow textures' quads Q1..Q4 (each grown by `margin` native pixels: post-process
// smoothing may blend a quad's edge into its neighbours) equal in two pictures.
bool same_outside_shadows(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int margin) {
  if (a.size() != b.size() || a.empty()) return false;
  const int q[4][4] = {{200, 40, 456, 296}, {480, 40, 504, 64}, {480, 100, 608, 228}, {0, 240, 320, 464}};
  for (int y = 0; y < g_h; y++)
    for (int x = 0; x < g_w; x++) {
      const int nx = x / g_scale_x, ny = y / g_scale;
      bool inside = false;
      for (const auto& r : q)
        inside = inside || (nx >= r[0] - margin && nx < r[2] + margin && ny >= r[1] - margin && ny < r[3] + margin);
      if (!inside && std::memcmp(&a[((size_t)y * g_w + x) * 4], &b[((size_t)y * g_w + x) * 4], 3) != 0) return false;
    }
  return true;
}

// One set of options: the texture options, the shadow quality, console colours and the window's picture.
void v040_set(render::TexFilter filter, int sharpness, int aniso, int shadow, int console, render::ScaleFilter scaling,
              int sharpen, int brightness) {
  set_options(filter, sharpness, aniso);
  render::set_shadow_quality(shadow);
  render::set_console_colour(console);
  set_window_options(scaling, sharpen, brightness);
}

void v040_defaults() {
  v040_set(render::TexFilter::Game, 0, 0, 1, 0, render::ScaleFilter::Bilinear, 0, 0);
}

int run_v040_all_scenes() {
  make_option_textures();
  render::set_copy_filter(false);  // (display copies without the console's deflicker filter: whole texels seen)
  GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);  // the game's pixel format, with dithering (console colours)
  GXSetDither(GX_TRUE);
  const int ww = 1280, wh = 720;  // the window of the window's pictures
  const bool square = g_scale_x == g_scale;
  char msg[240];
  std::printf("edge smoothing: %d samples%s, post-process smoothing: %s\n", render::edge_samples(),
              render::edge_sample_shading() ? " (every one shaded)" : "",
              render::post_smoothing() == render::PostAA::SMAA   ? "SMAA"
              : render::post_smoothing() == render::PostAA::FXAA ? "FXAA"
                                                                 : "off");

  // the defaults (and whatever edge and post-process smoothing the command line gave)
  v040_defaults();
  v040_all_scene("v040_default");
  const std::vector<uint8_t> def = g_img;
  const WinPic wdef = window_pic(ww, wh, "v040_default");
  const int blended_def = blended_in(2, 2, 62, 62);

  // set "nearest", with the shadows at normal first: the shadow pass may change only the shadow textures
  v040_set(render::TexFilter::Nearest, 4, 16, 1, 1, render::ScaleFilter::Area, 60, 20);
  v040_all_scene("v040_nearest_shadow_normal");
  const std::vector<uint8_t> nearest_normal = g_img;
  render::set_shadow_quality(4);
  v040_all_scene("v040_nearest");
  const std::vector<uint8_t> nearest = g_img;
  const WinPic wnearest = window_pic(ww, wh, "v040_nearest");
  check(nearest != def, "nearest set: another picture than the defaults");
  check(same_outside_shadows(nearest, nearest_normal, 4),
        "nearest set: shadows very high against normal changed only the shadow textures");
  check(nearest != nearest_normal, "nearest set: the shadow textures changed");
  if (square) {
    const int spread = q2_spread();
    std::snprintf(msg, sizeof msg, "nearest set, shadows very high: the minified stripes are even (spread %d)", spread);
    check(spread < 30, msg);
  }
  const int blended = blended_in(2, 2, 62, 62);
  std::snprintf(msg, sizeof msg, "nearest: the magnified checker shows whole texels (%d blended pixels, %d before)",
                blended, blended_def);
  check(blended * 4 < blended_def, msg);
  expect(130, 50, 255, 0, 0, 2, "nearest, sharper +4: detail level 0.25 - 1 = level 0");
  expect(256, 16, 255, 0, 0, 2, "sharper +4: 2 texels a pixel = level 0");
  expect(296, 16, 0, 255, 0, 2, "sharper +4: 4 texels a pixel = level 1");
  for (int y = 254; y < 262; y++)
    for (int x = 524; x < 532; x++) expect_block(x, y, console_value(129, x, y, true), "console colours: flat 129");
  expect(100, 380, 55, 155, 205, 4, "the boulders' pass at 2x: the INV quad inverted the colour");
  check(wnearest.px != wdef.px, "nearest set: another window picture (area, sharpening, brightness)");
  check_bars(wnearest, "nearest set");
  // the same options again: the same pictures
  v040_all_scene("v040_nearest_again");
  check(g_img == nearest, "nearest set again: the same picture, byte for byte");
  check(window_pic(ww, wh, "v040_nearest_again").px == wnearest.px, "nearest set again: the same window picture");

  // set "bilinear", with 1x first: anisotropic filtering against it
  v040_set(render::TexFilter::Bilinear, -4, 1, 2, 1, render::ScaleFilter::Nearest, 100, -20);
  v040_all_scene("v040_bilinear_1x");
  int plane1 = 0, plane16 = 0;
  const int fine1 = v040_ground_fine(plane1);
  const std::vector<uint8_t> bilinear1 = g_img;
  // (B and C at 1x: forced anisotropic filtering moves the detail level of a texture seen head-on too, each driver its
  // own way - on the test PC at 16x: Vulkan ~0.4 of a level coarser, OpenGL ~0.1 finer; docs/RENDERER.md "Known
  // approximations")
  expect(130, 50, 0, 255, 0, 2, "bilinear, softer -4: detail level 0.25 + 1 = level 1 only");
  expect(216, 16, 0, 255, 0, 2, "softer -4: 1 texel a pixel = level 1");
  expect(256, 16, 0, 0, 255, 2, "softer -4: 2 texels a pixel = level 2");
  check(blended_in(2, 2, 62, 62) > blended_def / 2, "bilinear: the magnified checker (no detail levels) as the game's");
  set_options(render::TexFilter::Bilinear, -4, 16);
  v040_all_scene("v040_bilinear");
  const int fine16 = v040_ground_fine(plane16);
  const WinPic wbilinear = window_pic(ww, wh, "v040_bilinear");
  std::printf("ground plane, pixels of the finest two levels: 1x %d (of %d), 16x %d (of %d); the GPU offers %dx\n",
              fine1, plane1, fine16, plane16, render::max_anisotropy());
  check(plane1 > 1000, "the ground plane is drawn");
  if (render::max_anisotropy() >= 16) {
    check(render::anisotropy_in_use() == 16, "anisotropic filtering 16x in use");
    check(fine16 > fine1, "16x keeps more of the finest levels than 1x, with every other option on");
  } else if (render::max_anisotropy() <= 1) {
    check(g_img == bilinear1, "no anisotropic filtering: 16x is the 1x picture");
  }
  if (square) {
    const int spread = q2_spread();
    std::snprintf(msg, sizeof msg, "bilinear set, shadows high: the minified stripes are even (spread %d)", spread);
    check(spread < 30, msg);
  }
  for (int y = 254; y < 262; y++)
    for (int x = 524; x < 532; x++) expect_block(x, y, console_value(129, x, y, true), "console colours: flat 129");
  check(wbilinear.px != wdef.px && wbilinear.px != wnearest.px, "bilinear set: another window picture");
  check_bars(wbilinear, "bilinear set");

  // every option back at its default: the pictures of before any option, byte for byte
  v040_defaults();
  v040_all_scene("v040_default_again");
  check(g_img == def, "every option back at its default: the picture of before, byte for byte");
  check(window_pic(ww, wh, "v040_default_again").px == wdef.px,
        "every option back at its default: the window's picture of before, byte for byte");

  render::set_copy_filter(true);
  GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
  return 0;
}
