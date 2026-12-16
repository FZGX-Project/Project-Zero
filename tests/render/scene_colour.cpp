// test_gx_scene --console-colour (0.4.0; docs/RENDERER.md "Console colours"): the console's 6-bit colours with
// dithering in display and texture copies (render.h set_console_colour). Included by test_gx_scene.cpp at the end of
// its helpers (it uses them); not compiled on its own. With "--msaa N" / "--ssaa N" the same on the multisampled EFB
// (the copies read its resolve), with "--wide" with the ultrawide option's wider EFB (3 EFB columns per native one).
//
// The console's 2x2 ordered dither adds 0 / 2 / 3 / 1 by the native pixel's (x, y) parity: (even, even) 0, (odd, even)
// 2, (even, odd) 3, (odd, odd) 1, to the 8-bit value less its top 2 bits, then keeps 6 bits; the copies read them back
// as (q << 2) | (q >> 4). A flat 129 so becomes 125 at (even, even) and 130 at the three others.

// The 64 values a 6-bit channel reads back as.
bool six_bit_value(int v) {
  const int q = v >> 2;
  return v == ((q << 2) | (q >> 4));
}

// The console's colour of `v` at native pixel (x, y) (dithered when `dither`).
int console_value(int v, int x, int y, bool dither) {
  const int d = dither ? (((x ^ y) & 1) * 2 + (y & 1)) : 0;
  const int q = dither ? ((v - (v >> 6)) + d) >> 2 : v >> 2;
  return (q << 2) | (q >> 4);
}

// Every internal pixel of native pixel (x, y) of the last frame is `v` (grey).
void expect_block(int x, int y, int v, const char* what) {
  for (int sy = 0; sy < g_scale; sy++)
    for (int sx = 0; sx < g_scale_x; sx++) {
      checks++;
      const int px = x * g_scale_x + sx, py = y * g_scale + sy;
      const uint8_t* p = &g_img[((size_t)py * g_w + px) * 4];
      if (p[0] != v || p[1] != v || p[2] != v) {
        std::fprintf(stderr, "[%s] %s: native pixel (%d,%d), EFB pixel (%d,%d) = (%d,%d,%d), expected %d\n",
                     g_scene.c_str(), what, x, y, sx, sy, p[0], p[1], p[2], v);
        failures++;
        return;
      }
    }
}

// The flat grey quad of the console colour scenes over the whole picture, copied and read back.
void draw_flat_scene(const char* name, int v) {
  begin_scene(name);
  vtx_pos_clr_tex(false);
  color_only_tev();
  quad(0, 0, 640, 480, 0.0f, GXColor{(uint8_t)v, (uint8_t)v, (uint8_t)v, 255});
  finish_frame();
}

void check_flat(int v, bool dither, const char* what) {
  for (int y = 100; y < 104; y++)
    for (int x = 200; x < 204; x++) expect_block(x, y, console_value(v, x, y, dither), what);
}

int run_colour_scenes() {
  render::set_copy_filter(false);  // (display copies without the console's deflicker filter)
  ortho_2d();
  GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);  // the game's pixel format, with dithering (avsystem.c)
  GXSetDither(GX_TRUE);
  char msg[200];

  // off (the default): the picture as before, 8 bits a channel
  draw_flat_scene("colour_off", 129);
  expect(200, 100, 129, 129, 129, 0, "console colours off: the colour as drawn");
  const std::vector<uint8_t> off = g_img;

  // on: the console's 2x2 pattern per native pixel
  render::set_console_colour(1);
  check(render::console_colour() == 1, "console colours switched on");
  draw_flat_scene("colour_flat129", 129);
  check_flat(129, true, "flat 129, dithered");
  expect(200, 100, 125, 125, 125, 0, "flat 129 at an (even, even) native pixel");
  expect(201, 100, 130, 130, 130, 0, "flat 129 at an (odd, even) native pixel");
  expect(200, 101, 130, 130, 130, 0, "flat 129 at an (even, odd) native pixel");
  expect(201, 101, 130, 130, 130, 0, "flat 129 at an (odd, odd) native pixel");

  // a gradient: every channel of every pixel on the 64 values
  begin_scene("colour_gradient");
  vtx_pos_clr_tex(false);
  color_only_tev();
  GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, 4);
  GXPosition3f32(0, 0, 0);
  GXColor4u8(0, 255, 40, 255);
  GXPosition3f32(0, 480, 0);
  GXColor4u8(0, 128, 200, 255);
  GXPosition3f32(640, 0, 0);
  GXColor4u8(255, 0, 90, 255);
  GXPosition3f32(640, 480, 0);
  GXColor4u8(255, 60, 255, 255);
  GXEnd();
  finish_frame();
  int off_set = 0, distinct = 0;
  bool seen[256] = {};
  for (size_t i = 0; i + 3 < g_img.size(); i += 4)
    for (int ch = 0; ch < 3; ch++) {
      if (!six_bit_value(g_img[i + ch])) off_set++;
      if (ch == 0 && !seen[g_img[i]]) seen[g_img[i]] = true, distinct++;
    }
  std::snprintf(msg, sizeof msg, "gradient: every channel on the 64 six-bit values (%d are not; %d reds)", off_set,
                distinct);
  check(off_set == 0 && distinct >= 60, msg);

  // without the game's dithering (GXSetDither off): the 6 bits only
  GXSetDither(GX_FALSE);
  draw_flat_scene("colour_no_dither", 129);
  check_flat(129, false, "flat 129, not dithered");
  GXSetDither(GX_TRUE);

  // an RGB8 EFB (the console has no 6-bit colours there): untouched
  GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
  draw_flat_scene("colour_rgb8", 129);
  check(g_img == off, "an RGB8 EFB: the picture as without the option");
  GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);

  // texture copies (RGBA8 and the intensity format IA8) are 6-bit too: copied with the option on, then drawn into a
  // display copy made with it off
  for (const auto& fmt : {std::pair<GXTexFmt, const char*>{GX_TF_RGBA8, "RGBA8"}, {GX_TF_IA8, "IA8"}}) {
    for (int on = 0; on < 2; on++) {
      std::snprintf(msg, sizeof msg, "colour_copy_%s_%s", fmt.second, on ? "on" : "off");
      render::set_console_colour(on);
      begin_scene(msg);
      vtx_pos_clr_tex(false);
      color_only_tev();
      quad(0, 0, 64, 64, 0.0f, GXColor{129, 129, 129, 255});
      GXSetTexCopySrc(0, 0, 64, 64);
      GXSetTexCopyDst(64, 64, fmt.first, GX_FALSE);
      GXCopyTex(g_copy, GX_TRUE);
      render::set_console_colour(0);
      vtx_pos_clr_tex(true);
      GXTexObj ct;
      GXInitTexObj(&ct, g_copy, 64, 64, fmt.first, GX_CLAMP, GX_CLAMP, GX_FALSE);
      GXInitTexObjLOD(&ct, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
      textured_tev(&ct);
      quad(200, 200, 264, 264, 0.0f, GXColor{255, 255, 255, 255}, true);
      finish_frame();
      // the 2x2 block at (220, 220): one value off, two with the dither pattern
      int lo = 255, hi = 0;
      for (int y = 220; y < 222; y++)
        for (int x = 220; x < 222; x++) {
          const int v = g_img[((size_t)(y * g_scale + g_scale / 2) * g_w + x * g_scale_x + g_scale_x / 2) * 4];
          lo = std::min(lo, v), hi = std::max(hi, v);
        }
      if (fmt.first == GX_TF_RGBA8) {
        if (on) {
          expect(220, 220, 125, 125, 125, 0, "RGBA8 copy: the console's colour at an (even, even) pixel");
          expect(221, 220, 130, 130, 130, 0, "RGBA8 copy: the console's colour at an (odd, even) pixel");
        } else {
          expect(220, 220, 129, 129, 129, 0, "RGBA8 copy without the option");
        }
      }
      std::snprintf(msg, sizeof msg, "%s copy %s: %s (%d .. %d)", fmt.second, on ? "on" : "off",
                    on ? "the dither pattern" : "one value", lo, hi);
      check(on ? hi > lo : hi == lo, msg);
      vtx_pos_clr_tex(false);
      color_only_tev();
    }
  }

  // a higher internal resolution: one dither cell per native pixel, every EFB pixel of it alike
  render::set_console_colour(1);
  const int base_scale = g_scale, base_scale_x = g_scale_x;
  render::set_internal_scale(3);
  g_scale = 3;
  g_scale_x = render::internal_scale_x100() / 100;
  draw_flat_scene("colour_flat129_scale3", 129);
  check_flat(129, true, "flat 129 at internal resolution 3x");
  render::set_internal_scale(1);
  g_scale = base_scale;
  g_scale_x = base_scale_x;

  // off again: the picture of before, byte for byte
  render::set_console_colour(0);
  draw_flat_scene("colour_off_again", 129);
  check(g_img == off, "console colours switched off: the picture of before, byte for byte");
  GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
  return 0;
}
