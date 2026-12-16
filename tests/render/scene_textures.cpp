// test_gx_scene --textures (0.4.0; docs/RENDERER.md "Texture options"): the texture options' scenes (filter,
// sharpness, anisotropic filtering; render.h set_texture_options). Included by test_gx_scene.cpp at the end of its
// helpers (it uses them: check, begin_scene, finish_frame, quad, ...); not compiled on its own.
//
// Every option must be ON where it applies and nowhere else:
// - the default options give the very same picture, also after other options were used (the samplers made again);
// - Nearest: a magnified 3D texture shows only whole texels; Bilinear: a texture at detail level 0.4 shows level 0
//   only where the game asks for a blend of levels 0 and 1;
// - sharpness +/-4 moves the detail level by one (3D and 2D draws), and the game's bias -1 with sharpness -4 is its
//   bias 0 with the default sharpness;
// - textures the game point-samples (Bilinear), 2D (orthographic) draws and EFB copies keep their filters;
// - anisotropic filtering: on a ground plane seen at a grazing angle, more pixels keep the finest detail levels with
//   4x than 1x and with 16x than 4x (a property: Vulkan and OpenGL drivers filter anisotropically in their own ways,
//   docs/RENDERER.md "Known approximations"); forced 4x on the game's own 4x is the game's picture; without
//   anisotropic filtering (the plain OpenGL 4.1 path) every value gives the default picture; Nearest never filters
//   anisotropically, also not a texture the game filters at 4x ("as the game asks" = 16x forced);
// - 20 live switches keep the backend's sampler count small (the old samplers are dropped).

alignas(32) uint8_t g_tex_checker[64];     // RGBA8 4x4: texel (x, y) red where x + y is even, else green
alignas(32) uint8_t g_tex_lvl[3 * 64];     // RGBA8 4x4 red, 2x2 green, 1x1 blue (a tile each)
alignas(32) uint8_t g_tex_ground[7 * 64];  // RGBA8 8x8 red, 4x4 green, 2x2 blue, 1x1 white (4 + 1 + 1 + 1 tiles)
alignas(32) uint8_t g_tex_copy[64 * 64 * 4];

// One 4x4 RGBA8 tile (64 bytes: the AR pairs, then the GB pairs) of texel colours f(x, y).
template <typename F>
void rgba8_tile(uint8_t* tile, F f) {
  for (int i = 0; i < 16; i++) {
    const GXColor c = f(i % 4, i / 4);
    tile[i * 2] = c.a, tile[i * 2 + 1] = c.r, tile[32 + i * 2] = c.g, tile[32 + i * 2 + 1] = c.b;
  }
}

void make_option_textures() {
  rgba8_tile(g_tex_checker, [](int x, int y) {
    return (x + y) % 2 == 0 ? GXColor{255, 0, 0, 255} : GXColor{0, 255, 0, 255};
  });
  const GXColor lv[4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}};
  for (int l = 0; l < 3; l++) rgba8_tile(g_tex_lvl + 64 * l, [&](int, int) { return lv[l]; });
  for (int t = 0; t < 7; t++) rgba8_tile(g_tex_ground + 64 * t, [&](int, int) { return lv[t < 4 ? 0 : t - 3]; });
}

// A perspective projection that maps (x, y, -1) to the native pixel (x, y) like ortho_2d: draws at z = -1 are 3D draws
// for the texture options (render.h: perspective draws) with exactly the texel / pixel ratios of 2D ones.
void persp_screen() {
  const float n = 0.5f, f = 100.0f;
  Mtx44 p = {};
  p[0][0] = 2.0f / 640.0f;
  p[0][2] = 1.0f;
  p[1][1] = -2.0f / 480.0f;
  p[1][2] = -1.0f;
  p[2][2] = -n / (f - n);
  p[2][3] = -(f * n) / (f - n);
  p[3][2] = -1.0f;
  GXSetProjection(p, GX_PERSPECTIVE);
}

// The picture's pixel at native (x, y) (its centre at the internal resolution).
const uint8_t* pix(int x, int y) {
  const int px = x * g_scale_x + g_scale_x / 2, py = y * g_scale + g_scale / 2;
  return &g_img[((size_t)py * g_w + px) * 4];
}

// Every picture pixel of the native rectangle equal in two pictures of the same size.
bool same_region(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int x0, int y0, int x1, int y1) {
  if (a.size() != b.size() || a.empty()) return false;
  for (int y = y0 * g_scale; y < y1 * g_scale && y < g_h; y++)
    for (int x = x0 * g_scale_x; x < x1 * g_scale_x && x < g_w; x++)
      if (std::memcmp(&a[((size_t)y * g_w + x) * 4], &b[((size_t)y * g_w + x) * 4], 3) != 0) return false;
  return true;
}

// The pixels of the native rectangle that are not a whole texel colour of the checker (pure red or pure green).
int blended_in(int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0 * g_scale; y < y1 * g_scale; y++)
    for (int x = x0 * g_scale_x; x < x1 * g_scale_x; x++) {
      const uint8_t* p = &g_img[((size_t)y * g_w + x) * 4];
      const bool red = p[0] == 255 && p[1] == 0, green = p[0] == 0 && p[1] == 255;
      if (!red && !green) n++;
    }
  return n;
}

void init_tex(GXTexObj* t, void* data, int w, int h, bool mip, GXTexFilter min, GXTexFilter mag, float max_lod,
              float bias = 0.0f, GXAnisotropy aniso = GX_ANISO_1) {
  GXInitTexObj(t, data, (u16)w, (u16)h, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, mip ? GX_TRUE : GX_FALSE);
  GXInitTexObjLOD(t, min, mag, 0.0f, max_lod, bias, GX_FALSE, GX_FALSE, aniso);
}

// The scenes of every option (native positions):
//  A (0,0)-(64,64)        3D, the checker magnified 16x (the game's filters: linear, no detail levels)
//  B (80,0)-(180,100)     3D, levels red / green / blue at detail level 0.4, blended (LIN_MIP_LIN)
//  C (200..312, 0..32)    3D, levels at 1, 2, 4 texels a pixel, nearest level (NEAR_MIP_NEAR)
//  D (330,0)-(394,64)     3D, the checker magnified, point-sampled by the game
//  E (0,120)-(64,184)     2D, the checker magnified 16x (linear)
//  F (200..312, 120..152) 2D, as C
//  H (320,120)-(352,152)  3D, levels at 2 texels a pixel with the game's bias -1
//  G (420,0)-(548,128)    3D, an EFB copy (a colour gradient drawn at (560,400)) magnified 2x, linear
void draw_option_scene(const char* name) {
  begin_scene(name);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  // the EFB copy's source: a colour gradient, copied before anything else is drawn
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  GXPosition3f32(560, 400, 0), GXColor4u8(255, 0, 0, 255);
  GXPosition3f32(624, 400, 0), GXColor4u8(0, 255, 0, 255);
  GXPosition3f32(624, 464, 0), GXColor4u8(0, 0, 255, 255);
  GXPosition3f32(560, 464, 0), GXColor4u8(255, 255, 0, 255);
  GXEnd();
  GXSetTexCopySrc(560, 400, 64, 64);
  GXSetTexCopyDst(64, 64, GX_TF_RGBA8, GX_FALSE);
  GXCopyTex(g_tex_copy, GX_FALSE);
  GXInvalidateTexAll();

  vtx_pos_clr_tex(true);
  const GXColor white{255, 255, 255, 255};
  GXTexObj checker, lin_levels, near_levels, point, biased, copy;
  init_tex(&checker, g_tex_checker, 4, 4, false, GX_LINEAR, GX_LINEAR, 0);
  init_tex(&lin_levels, g_tex_lvl, 4, 4, true, GX_LIN_MIP_LIN, GX_LINEAR, 2);
  init_tex(&near_levels, g_tex_lvl, 4, 4, true, GX_NEAR_MIP_NEAR, GX_NEAR, 2);
  init_tex(&point, g_tex_checker, 4, 4, false, GX_NEAR, GX_NEAR, 0);
  init_tex(&biased, g_tex_lvl, 4, 4, true, GX_NEAR_MIP_NEAR, GX_NEAR, 2, -1.0f);
  GXInitTexObj(&copy, g_tex_copy, 64, 64, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&copy, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);

  persp_screen();
  textured_tev(&checker);
  quad(0, 0, 64, 64, -1.0f, white, true);  // A
  textured_tev(&lin_levels);
  const float r04 = 100.0f * std::pow(2.0f, 0.4f) / 4.0f;  // 2^0.4 texels a pixel: detail level 0.4
  quad(80, 0, 180, 100, -1.0f, white, true, 0, 0, r04, r04);  // B
  textured_tev(&near_levels);
  quad(200, 0, 232, 32, -1.0f, white, true, 0, 0, 8, 8);    // C: 1 texel a pixel
  quad(240, 0, 272, 32, -1.0f, white, true, 0, 0, 16, 16);  //    2
  quad(280, 0, 312, 32, -1.0f, white, true, 0, 0, 32, 32);  //    4
  textured_tev(&point);
  quad(330, 0, 394, 64, -1.0f, white, true);  // D
  textured_tev(&biased);
  quad(320, 120, 352, 152, -1.0f, white, true, 0, 0, 16, 16);  // H
  textured_tev(&copy);
  quad(420, 0, 548, 128, -1.0f, white, true);  // G
  ortho_2d();
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  textured_tev(&checker);
  quad(0, 120, 64, 184, 0.0f, white, true);  // E
  textured_tev(&near_levels);
  quad(200, 120, 232, 152, 0.0f, white, true, 0, 0, 8, 8);  // F
  quad(240, 120, 272, 152, 0.0f, white, true, 0, 0, 16, 16);
  quad(280, 120, 312, 152, 0.0f, white, true, 0, 0, 32, 32);
  finish_frame();
}

void set_options(render::TexFilter f, int sharpness, int aniso) {
  render::TextureOptions o;
  o.filter = f;
  o.sharpness_q = sharpness;
  o.aniso = aniso;
  render::set_texture_options(o);
}

// The level colour (0 red, 1 green, 2 blue, 3 white; -1 none) of a pixel.
int level_of(const uint8_t* p) {
  if (p[0] > 200 && p[1] > 200 && p[2] > 200) return 3;
  if (p[0] > p[1] + 40 && p[0] > p[2] + 40) return 0;
  if (p[1] > p[0] + 40 && p[1] > p[2] + 40) return 1;
  if (p[2] > p[0] + 40 && p[2] > p[1] + 40) return 2;
  return -1;
}

// A ground plane seen at a grazing angle (the floor of a corridor towards the horizon), its texture's levels coloured:
// the pixels of the finest two levels (red, green) among all of the plane's.
int ground_fine_pixels(const char* name, GXAnisotropy game_aniso, int& plane_pixels) {
  begin_scene(name);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  const float n = 1.0f, f = 200.0f, cot = 1.0f / std::tan(30.0f * 3.14159265f / 180.0f);
  Mtx44 p = {};
  p[0][0] = cot / (4.0f / 3.0f);
  p[1][1] = cot;
  p[2][2] = -n / (f - n);
  p[2][3] = -(f * n) / (f - n);
  p[3][2] = -1.0f;
  GXSetProjection(p, GX_PERSPECTIVE);
  vtx_pos_clr_tex(true);
  GXTexObj ground;
  GXInitTexObj(&ground, g_tex_ground, 8, 8, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, GX_TRUE);
  GXInitTexObjLOD(&ground, GX_LIN_MIP_NEAR, GX_LINEAR, 0, 3, 0, GX_FALSE, GX_FALSE, game_aniso);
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
  finish_frame();
  ortho_2d();
  int fine = 0;
  plane_pixels = 0;
  for (int y = 0; y < g_h; y++)
    for (int x = 0; x < g_w; x++) {
      const uint8_t* q = &g_img[((size_t)y * g_w + x) * 4];
      if (q[0] == 10 && q[1] == 20 && q[2] == 30) continue;  // the clear colour: not the plane
      plane_pixels++;
      const int l = level_of(q);
      if (l == 0 || l == 1) fine++;
    }
  return fine;
}

int run_texture_scenes() {
  make_option_textures();
  render::set_copy_filter(false);  // (the display copy's vertical filter would blend picture rows: whole texels seen)
  ortho_2d();
  const auto opts = [](render::TexFilter f, int s, int a) {
    render::TextureOptions o;
    o.filter = f, o.sharpness_q = s, o.aniso = a;
    return o;
  };

  // the default options: the picture of no call at all
  draw_option_scene("tex_default");
  const std::vector<uint8_t> def = g_img;
  render::set_texture_options(render::TextureOptions{});
  draw_option_scene("tex_default_set");
  check(g_img == def, "the default options set explicitly: the same picture");
  check(blended_in(0, 0, 64, 64) > 0, "default: the magnified 3D checker is blended between texels");
  {
    const uint8_t* b = pix(130, 50);
    check(b[0] > 110 && b[0] < 200 && b[1] > 60 && b[1] < 150, "default: detail level 0.4 blends red and green");
  }
  expect(216, 16, 255, 0, 0, 0, "default: 1 texel a pixel = level 0");
  expect(256, 16, 0, 255, 0, 0, "default: 2 texels a pixel = level 1");
  expect(296, 16, 0, 0, 255, 0, "default: 4 texels a pixel = level 2");

  // Nearest
  set_options(render::TexFilter::Nearest, 0, 0);
  check(render::texture_options() == opts(render::TexFilter::Nearest, 0, 0), "texture_options() returns them");
  draw_option_scene("tex_nearest");
  check(blended_in(0, 0, 64, 64) == 0, "nearest: the magnified 3D checker shows whole texels only");
  check(same_region(g_img, def, 0, 120, 64, 184), "nearest: the 2D checker keeps its filter");
  check(same_region(g_img, def, 330, 0, 394, 64), "nearest: the point-sampled checker is unchanged");
  check(same_region(g_img, def, 420, 0, 548, 128), "nearest: the EFB copy keeps its filter");
  check(same_region(g_img, def, 200, 0, 312, 32), "nearest: nearest-level textures unchanged");
  {
    const uint8_t* b = pix(130, 50);
    check(b[0] > 110 && b[0] < 200 && b[1] > 60 && b[1] < 150, "nearest: the levels are still blended");
  }

  // Bilinear
  set_options(render::TexFilter::Bilinear, 0, 0);
  draw_option_scene("tex_bilinear");
  expect(130, 50, 255, 0, 0, 2, "bilinear: detail level 0.4 shows level 0 only");
  check(same_region(g_img, def, 0, 0, 64, 64), "bilinear: a linear texture without levels unchanged");
  check(same_region(g_img, def, 330, 0, 394, 64), "bilinear: the point-sampled checker is unchanged");
  check(same_region(g_img, def, 200, 0, 312, 32), "bilinear: the game's point-sampled levels unchanged");
  check(same_region(g_img, def, 0, 120, 312, 184), "bilinear: 2D draws unchanged");
  check(same_region(g_img, def, 420, 0, 548, 128), "bilinear: the EFB copy unchanged");

  // sharpness: a quarter level a step
  set_options(render::TexFilter::Game, 4, 0);
  draw_option_scene("tex_sharper");
  expect(216, 16, 255, 0, 0, 0, "sharper +4: 1 texel a pixel = level 0 (the first level)");
  expect(256, 16, 255, 0, 0, 0, "sharper +4: 2 texels a pixel = level 0");
  expect(296, 16, 0, 255, 0, 0, "sharper +4: 4 texels a pixel = level 1");
  expect(256, 136, 255, 0, 0, 0, "sharper +4: 2D draws too (2 texels a pixel = level 0)");
  expect(130, 50, 255, 0, 0, 2, "sharper +4: detail level 0.4 - 1 = level 0");
  check(same_region(g_img, def, 0, 0, 64, 64), "sharper: a texture without levels unchanged");
  check(same_region(g_img, def, 420, 0, 548, 128), "sharper: the EFB copy unchanged");
  set_options(render::TexFilter::Game, -4, 0);
  draw_option_scene("tex_softer");
  expect(216, 16, 0, 255, 0, 0, "softer -4: 1 texel a pixel = level 1");
  expect(256, 16, 0, 0, 255, 0, "softer -4: 2 texels a pixel = level 2");
  expect(296, 16, 0, 0, 255, 0, "softer -4: 4 texels a pixel = level 2 (the last level)");
  expect(216, 136, 0, 255, 0, 0, "softer -4: 2D draws too");
  {
    // the game's bias -1 with sharpness -4 = bias 0 with the default sharpness (H against C's 2-texel quad)
    bool same = true;
    for (int y = 0; y < 32 * g_scale && same; y++)
      for (int x = 0; x < 32 * g_scale_x && same; x++) {
        const uint8_t* h = &g_img[((size_t)(120 * g_scale + y) * g_w + 320 * g_scale_x + x) * 4];
        const uint8_t* c = &def[((size_t)y * g_w + 240 * g_scale_x + x) * 4];
        same = std::memcmp(h, c, 3) == 0;
      }
    check(same, "the game's bias -1 with sharpness -4 = its bias 0 with the default sharpness");
  }
  set_options(render::TexFilter::Game, 8, 0);
  draw_option_scene("tex_sharpest");
  expect(296, 16, 255, 0, 0, 0, "sharper +8: 4 texels a pixel = level 0");

  // back to the defaults: the very same picture (the samplers are made again)
  render::set_texture_options(render::TextureOptions{});
  draw_option_scene("tex_default_again");
  check(g_img == def, "the default options again: the same picture as before any option");

  // anisotropic filtering on a grazing ground plane
  int px1 = 0, px4 = 0, px16 = 0, pxg = 0;
  const int base = ground_fine_pixels("af_default", GX_ANISO_1, px1);
  const std::vector<uint8_t> pic_default = g_img;
  const int max_af = render::max_anisotropy();
  std::printf("anisotropic filtering: the GPU offers %dx\n", max_af);
  set_options(render::TexFilter::Game, 0, 1);
  const int af1 = ground_fine_pixels("af_1x", GX_ANISO_1, px1);
  const std::vector<uint8_t> pic1 = g_img;
  set_options(render::TexFilter::Game, 0, 4);
  const int af4 = ground_fine_pixels("af_4x", GX_ANISO_1, px4);
  const std::vector<uint8_t> pic4 = g_img;
  set_options(render::TexFilter::Game, 0, 16);
  const int af16 = ground_fine_pixels("af_16x", GX_ANISO_1, px16);
  const std::vector<uint8_t> pic16 = g_img;
  std::printf("ground plane, pixels of the finest two levels: default %d, 1x %d, 4x %d, 16x %d (of %d)\n", base, af1,
              af4, af16, px1);
  check(pic1 == pic_default, "forced 1x = the game's own 1x");
  if (max_af >= 4) {
    check(render::anisotropy_in_use() == std::min(16, max_af), "anisotropy_in_use: the forced count, limited");
    check(af4 > af1, "4x keeps more of the finest levels than 1x");
    if (max_af >= 16) check(af16 > af4, "16x keeps more of the finest levels than 4x");
    // forced 4x on a texture the game filters at 4x: the game's own picture
    render::set_texture_options(render::TextureOptions{});
    const int game4 = ground_fine_pixels("af_game_4x", GX_ANISO_4, pxg);
    const std::vector<uint8_t> game4pic = g_img;
    set_options(render::TexFilter::Game, 0, 4);
    ground_fine_pixels("af_forced_4x_on_4x", GX_ANISO_4, pxg);
    check(g_img == game4pic, "forced 4x on the game's 4x = the game's picture");
    check(game4 == af4, "the game's 4x = forced 4x on a 1x texture");
    // nearest: anisotropic filtering is not used (point sampling)
    set_options(render::TexFilter::Nearest, 0, 16);
    ground_fine_pixels("af_16x_nearest", GX_ANISO_1, pxg);
    const std::vector<uint8_t> n16 = g_img;
    set_options(render::TexFilter::Nearest, 0, 0);
    ground_fine_pixels("af_game_nearest", GX_ANISO_1, pxg);
    check(g_img == n16, "nearest: anisotropic filtering not used");
  } else {
    // no anisotropic filtering (the plain OpenGL 4.1 path): every value is the default picture
    check(render::anisotropy_in_use() == 0, "no anisotropic filtering: none in use");
    check(pic4 == pic_default && pic16 == pic_default, "no anisotropic filtering: every value = the default");
  }
  // Nearest on a texture the game filters at 4x (the track surfaces, most course textures): no anisotropic filtering
  // either, so "as the game asks" gives the picture of 16x forced (point sampling; on every API)
  set_options(render::TexFilter::Nearest, 0, 16);
  ground_fine_pixels("af_16x_nearest_on_4x", GX_ANISO_4, pxg);
  const std::vector<uint8_t> n16_on4 = g_img;
  set_options(render::TexFilter::Nearest, 0, 0);
  ground_fine_pixels("af_game_nearest_on_4x", GX_ANISO_4, pxg);
  check(g_img == n16_on4, "nearest on the game's 4x: anisotropic filtering not used (as the game asks = 16x)");

  // 20 live switches: the backend keeps only the samplers of the options in use
  render::set_texture_options(render::TextureOptions{});
  draw_option_scene("tex_live_start");
  const uint64_t start = render::resources().samplers;
  uint64_t most = start;
  const render::TexFilter filters[3] = {render::TexFilter::Game, render::TexFilter::Bilinear,
                                        render::TexFilter::Nearest};
  for (int i = 0; i < 20; i++) {
    set_options(filters[i % 3], (i % 5) - 2, (i % 4) == 0 ? 0 : 1 << (i % 5));
    draw_option_scene("tex_live");
    most = std::max(most, render::resources().samplers);
  }
  std::printf("samplers: %llu at the start, at most %llu during 20 switches\n", (unsigned long long)start,
              (unsigned long long)most);
  check(most <= start + 4, "20 live switches: the sampler count stays small");
  render::set_texture_options(render::TextureOptions{});
  draw_option_scene("tex_live_end");
  check(g_img == def, "after the switches, the defaults: the same picture");
  render::set_copy_filter(true);
  return 0;
}
