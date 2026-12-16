// test_gx_scene --copy-to-memory (0.6.0; docs/RENDERER.md "Copies read by the CPU"): an EFB copy read back into
// memory with gx.h GXPortCopyToMemory, as game.c does with the race captures of the Master-class staff roll. Included
// by test_gx_scene.cpp at the end of its helpers (it uses them); not compiled on its own. Run only with that switch, so
// the default scenes' pictures and summary (tools/render/vk_guard.py compares them) stay as they were. With
// "--opengl" on OpenGL (FZGX_GL_PLAIN41=1: the plain 4.1 path), with "--wide" on the ultrawide option's wider EFB (3
// EFB columns per native one).
//
// The scenes draw the race capture's frame (640 x 448 native pixels: coloured bars and boxes at known columns), copy it
// as the game does (GX_TF_I8 at half size, 320 x 224 = 71680 bytes) and read it back:
//  - every texel whose source area (and one native pixel around it, the copy's 2x2 box) has one colour is that
//    colour's intensity Y (+- 1; yellow 210), every other one lies between its area's colours; the texels are at their
//    tiled places (8 x 4 texel blocks);
//  - with a display aspect above 16:9 at the copy (21:9: k = 1.3125, 32:9: k = 2) only the native columns
//    320 + (x - 320) / k are taken (the console's 16:9 view): the red and green bars at the edges are cut, the white
//    bar in the middle lands at x = 160; the aspect is the one at the copy, not at the read-back;
//  - a second read-back, one at an address without a copy and one at nullptr answer GX_FALSE and change no byte;
//  - the copy is forgotten (one EFB copy entry less), and a texture on the buffer afterwards is decoded from its bytes
//    (one texture upload) and shows them; the EFB is unchanged by the read-back;
//  - a copy repeated to the same address (the game's countdown copies every frame) reads back the newest one;
//  - an RGB565 copy (16-bit texels, big-endian, 4 x 4 blocks), written only up to the size given;
//  - with frame interpolation on, the read-back while a picture is recorded that samples the copy (its texture is kept
//    until the recordings no longer draw it, then freed).
// "--copy-to-memory-bench" (development): the read-back's cost at the internal resolution 3 (16:9, the copy texture
// 960 x 672) and 6 at 32:9 (5120 x 1344), five read-backs each, the median (docs/RENDERER.md cost table).

alignas(32) uint8_t g_capture[71680];       // the race capture: 320 x 224 I8
alignas(32) uint8_t g_capture_before[71680];
alignas(32) uint8_t g_rgb565[64 * 32 * 2];  // 64 x 32 RGB565
alignas(32) uint8_t g_no_copy[256];

constexpr int kCapW = 320, kCapH = 224;  // the capture's native size (half of the 640 x 448 source)

// The intensity an I8 copy makes of a colour (copy.frag: Y = 0.257 R + 0.504 G + 0.098 B + 16, 8 bits a channel).
int intensity(int r, int g, int b) { return (int)std::lround(0.257 * r + 0.504 * g + 0.098 * b + 16.0); }

// The capture frame's colour at native pixel (x, y) (draw_capture_frame), as an intensity.
int capture_frame_y(int x, int y) {
  if (x >= 316 && x < 324) return intensity(255, 255, 255);                       // white bar in the middle
  if (x >= 100 && x < 300 && y >= 20 && y < 200) return intensity(255, 255, 0);   // yellow box, top left
  if (x >= 340 && x < 540 && y >= 240 && y < 430) return intensity(0, 0, 255);    // blue box, bottom right
  if (x < 72) return intensity(255, 0, 0);                                         // red bar at the left edge
  if (x >= 568) return intensity(0, 255, 0);                                       // green bar at the right edge
  return intensity(0, 0, 0);
}

void draw_capture_frame(const char* name) {
  begin_scene(name);
  vtx_pos_clr_tex(false);
  color_only_tev();
  quad(0, 0, 640, 448, 0.0f, GXColor{0, 0, 0, 255});
  quad(0, 0, 72, 448, 0.0f, GXColor{255, 0, 0, 255});
  quad(568, 0, 640, 448, 0.0f, GXColor{0, 255, 0, 255});
  quad(100, 20, 300, 200, 0.0f, GXColor{255, 255, 0, 255});
  quad(340, 240, 540, 430, 0.0f, GXColor{0, 0, 255, 255});
  quad(316, 0, 324, 448, 0.0f, GXColor{255, 255, 255, 255});
}

// The race capture's copy: the 640 x 448 frame as I8 at half size into `dest`.
void copy_capture(void* dest) {
  GXSetTexCopySrc(0, 0, 640, 448);
  GXSetTexCopyDst(kCapW, kCapH, GX_TF_I8, GX_TRUE);
  GXCopyTex(dest, GX_FALSE);
}

// I8 texel (x, y) of a tiled image `w` texels wide (blocks of 8 x 4 texels, 32 bytes, row by row).
int i8_texel(const uint8_t* b, int w, int x, int y) {
  return b[((y / 4) * ((w + 7) / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8];
}

// RGB565 texel (x, y) of a tiled image `w` texels wide (blocks of 4 x 4 texels, big-endian).
int rgb565_texel(const uint8_t* b, int w, int x, int y) {
  const uint8_t* p = b + ((y / 4) * ((w + 3) / 4) + x / 4) * 32 + ((y % 4) * 4 + x % 4) * 2;
  return (p[0] << 8) | p[1];
}

// Checks every texel of the read-back capture `b` against the frame: the console's view is native columns
// 320 + (x - 320) / k. Returns the number of texels whose area had one colour (checked exactly).
int check_capture(const uint8_t* b, double k, const char* what) {
  int exact = 0, bad = 0;
  for (int ty = 0; ty < kCapH; ty++) {
    for (int tx = 0; tx < kCapW; tx++) {
      // the texel's source area in native pixels, one pixel more on every side (the copy's box filter)
      const double a = 320.0 + (2.0 * tx - 320.0) / k, z = 320.0 + (2.0 * tx + 2.0 - 320.0) / k;
      const int x0 = std::max(0, (int)std::floor(a) - 1), x1 = std::min(639, (int)std::ceil(z));
      const int y0 = std::max(0, 2 * ty - 1), y1 = std::min(447, 2 * ty + 2);
      int lo = 255, hi = 0;
      for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
          const int v = capture_frame_y(x, y);
          lo = std::min(lo, v), hi = std::max(hi, v);
        }
      const int got = i8_texel(b, kCapW, tx, ty);
      if (lo == hi) exact++;
      if (got < lo - 1 || got > hi + 1) {
        if (bad++ < 5)
          std::fprintf(stderr, "[%s] %s: texel (%d,%d) = %d, expected %d..%d\n", g_scene.c_str(), what, tx, ty, got, lo,
                       hi);
      }
    }
  }
  checks++;
  if (bad) {
    std::fprintf(stderr, "[%s] %s: %d of %d texels wrong\n", g_scene.c_str(), what, bad, kCapW * kCapH);
    failures++;
  }
  return exact;
}

void expect_texel(const uint8_t* b, int x, int y, int v, const char* what) {
  checks++;
  const int got = i8_texel(b, kCapW, x, y);
  if (std::abs(got - v) > 1) {
    std::fprintf(stderr, "[%s] %s: texel (%d,%d) = %d, expected %d\n", g_scene.c_str(), what, x, y, got, v);
    failures++;
  }
}

// One read-back of the capture frame copied at display aspect `aspect` (the read-back itself at 4:3); `k` the widening
// it means.
void run_capture_scene(const char* name, float aspect, double k) {
  draw_capture_frame(name);
  std::memset(g_capture, 0xA5, sizeof g_capture);
  render::set_display_aspect(aspect);
  copy_capture(g_capture);
  render::set_display_aspect(4.0f / 3.0f);  // (the aspect stamped at the copy counts)
  const uint64_t copies = render::resources().efb_copies, readbacks = render::stats().copy_readbacks;
  check(GXPortCopyToMemory(g_capture, sizeof g_capture) == GX_TRUE, "the copy is read back");
  check(render::stats().copy_readbacks == readbacks + 1, "one read-back counted");
  check(render::resources().efb_copies + 1 == copies, "the copy is forgotten after its read-back");
  const int exact = check_capture(g_capture, k, "read-back capture");
  check(exact > kCapW * kCapH * 3 / 4, "most texels lie inside one colour");
  const int white = intensity(255, 255, 255), black = intensity(0, 0, 0);
  expect_texel(g_capture, 160, 112, white, "the middle column (native 320) at x = 160");
  expect_texel(g_capture, 159, 112, white, "native 318 / 319 at x = 159 (white bar)");
  if (k > 1.2 && k < 1.4) {
    expect_texel(g_capture, 0, 50, black, "21:9: the red edge bar is cut");
    expect_texel(g_capture, 319, 50, black, "21:9: the green edge bar is cut");
    expect_texel(g_capture, 20, 50, intensity(255, 255, 0), "21:9: native 107 / 108 is yellow");
  } else if (k > 1.9) {
    expect_texel(g_capture, 0, 50, intensity(255, 255, 0), "32:9: the first texel is native column 160 (yellow)");
    expect_texel(g_capture, 319, 150, intensity(0, 0, 255), "32:9: the last texel is native column 479 (blue)");
  } else {
    expect_texel(g_capture, 0, 50, intensity(255, 0, 0), "16:9 and narrower: the red edge bar is kept");
    expect_texel(g_capture, 319, 50, intensity(0, 255, 0), "16:9 and narrower: the green edge bar is kept");
    expect_texel(g_capture, 80, 50, intensity(255, 255, 0), "native 160 / 161 (yellow box)");
    expect_texel(g_capture, 220, 170, intensity(0, 0, 255), "native 440 / 441, row 340 (blue box)");
    expect_texel(g_capture, 80, 105, black, "row 210 below the yellow box (the rows are not upside down)");
  }
  finish_frame();
}

int run_copy_to_memory_scenes() {
  ortho_2d();

  // 1. the race capture at 4:3, then what the read-back leaves: the copy forgotten, the memory a texture
  run_capture_scene("copy_to_memory_4x3", 4.0f / 3.0f, 1.0);
  {
    draw_capture_frame("copy_to_memory_after");
    std::memset(g_capture, 0xA5, sizeof g_capture);
    copy_capture(g_capture);
    check(GXPortCopyToMemory(g_capture, sizeof g_capture) == GX_TRUE, "read back");
    std::memcpy(g_capture_before, g_capture, sizeof g_capture);
    check(GXPortCopyToMemory(g_capture, sizeof g_capture) == GX_FALSE, "a second read-back: no copy kept any more");
    check(std::memcmp(g_capture_before, g_capture, sizeof g_capture) == 0, "... and the memory is unchanged");
    std::memset(g_no_copy, 0x5A, sizeof g_no_copy);
    check(GXPortCopyToMemory(g_no_copy, sizeof g_no_copy) == GX_FALSE, "no copy at this address");
    bool same = true;
    for (uint8_t v : g_no_copy) same = same && v == 0x5A;
    check(same, "... and its memory is unchanged");
    check(GXPortCopyToMemory(nullptr, 64) == GX_FALSE, "nullptr");
    // memory the game wrote after its copy: the port cannot tell which bytes were written, so the memory keeps all of
    // them as they are and the copy is dropped (on the console the bytes the game did not write, as byte 0 here, would
    // hold the copy's texels: the port's choice for a case the game never makes, gx.h GXPortCopyToMemory)
    GXSetTexCopySrc(0, 0, 16, 8);
    GXSetTexCopyDst(8, 4, GX_TF_I8, GX_TRUE);
    GXCopyTex(g_no_copy, GX_FALSE);
    g_no_copy[3] = 7;
    const uint64_t copies = render::resources().efb_copies;
    check(GXPortCopyToMemory(g_no_copy, sizeof g_no_copy) == GX_FALSE, "the game wrote the memory after the copy");
    check(g_no_copy[3] == 7 && g_no_copy[0] == 0x5A, "... and its bytes stay");
    check(render::resources().efb_copies + 1 == copies, "... and the copy is dropped");
    // a texture on the buffer now: decoded from the bytes written (one upload), drawn over the top left
    const uint64_t uploads = render::stats().texture_uploads;
    vtx_pos_clr_tex(true);
    GXTexObj t;
    GXInitTexObj(&t, g_capture, kCapW, kCapH, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&t, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    textured_tev(&t);
    quad(0, 0, (float)kCapW, (float)kCapH, 0.0f, GXColor{255, 255, 255, 255}, true);
    finish_frame();
    check(render::stats().texture_uploads == uploads + 1, "the buffer is decoded from memory (the copy forgotten)");
    const int yellow = intensity(255, 255, 0), white = intensity(255, 255, 255);
    expect(80, 50, yellow, yellow, yellow, 1, "texel (80,50) of the memory: yellow's intensity");
    expect(160, 5, white, white, white, 1, "texel (160,5) of the memory: white's intensity");
    expect(10, 100, intensity(255, 0, 0), intensity(255, 0, 0), intensity(255, 0, 0), 1, "texel (10,100): red's");
    expect(440, 340, 0, 0, 255, 0, "the EFB outside the quad: the frame's blue box, untouched by the read-back");
    vtx_pos_clr_tex(false);
    color_only_tev();
  }

  // 2. 16:9 (the game's wide screen mode: no widening), 21:9 and 32:9 (the ultrawide option's widened race pictures)
  run_capture_scene("copy_to_memory_16x9", 16.0f / 9.0f, 1.0);
  run_capture_scene("copy_to_memory_21x9", 21.0f / 9.0f, (21.0 / 9.0) / (16.0 / 9.0));
  run_capture_scene("copy_to_memory_32x9", 32.0f / 9.0f, 2.0);

  // 3. a copy the game repeats to the same address (the capture countdown copies every frame): the newest is read
  draw_capture_frame("copy_to_memory_repeat");
  copy_capture(g_capture);
  quad(0, 0, 640, 448, 0.0f, GXColor{128, 128, 128, 255});
  copy_capture(g_capture);
  check(GXPortCopyToMemory(g_capture, sizeof g_capture) == GX_TRUE, "read back");
  {
    const int grey = intensity(128, 128, 128);
    expect_texel(g_capture, 0, 0, grey, "the newest copy (grey), top left");
    expect_texel(g_capture, 160, 112, grey, "the newest copy (grey), middle");
    expect_texel(g_capture, 319, 223, grey, "the newest copy (grey), bottom right");
  }
  finish_frame();

  // 4. RGB565 at full size (not intensity: the colours), written up to the size given only
  draw_capture_frame("copy_to_memory_rgb565");
  std::memset(g_rgb565, 0xA5, sizeof g_rgb565);  // (before the copy: memory written after it would end the copy)
  GXSetTexCopySrc(280, 180, 64, 32);
  GXSetTexCopyDst(64, 32, GX_TF_RGB565, GX_FALSE);
  GXCopyTex(g_rgb565, GX_FALSE);
  check(GXPortCopyToMemory(g_rgb565, 2048) == GX_TRUE, "RGB565 read back");
  {
    struct {
      int x, y, v;
      const char* what;
    } const want[] = {{5, 5, 0xFFE0, "native (285,185): yellow"},
                      {30, 5, 0x0000, "native (310,185): black"},
                      {40, 5, 0xFFFF, "native (320,185): white"},
                      {5, 15, 0xFFE0, "native (285,195): yellow (the box ends at row 200)"},
                      {5, 25, 0xA5A5, "row 25 lies past the 2048 bytes given: not written"},
                      {62, 3, 0x0000, "native (342,183): black"}};
    for (const auto& w : want) {
      const int got = rgb565_texel(g_rgb565, 64, w.x, w.y);
      checks++;
      if (got != w.v) {
        std::fprintf(stderr, "[%s] RGB565 texel (%d,%d) = %04X, expected %04X (%s)\n", g_scene.c_str(), w.x, w.y, got,
                     w.v, w.what);
        failures++;
      }
    }
    bool rest = true;
    for (size_t i = 2048; i < sizeof g_rgb565; i++) rest = rest && g_rgb565[i] == 0xA5;
    check(rest, "nothing written past the size given (2048 of 4096 bytes)");
  }
  finish_frame();

  // 5. frame interpolation on: a recorded picture samples the copy, then the copy is read back (its texture is kept for
  // the recordings, then given back)
  {
    const uint64_t textures = render::resources().textures;
    render::set_interpolation(true);
    draw_capture_frame("copy_to_memory_interp");
    copy_capture(g_capture);
    vtx_pos_clr_tex(true);
    GXTexObj t;
    GXInitTexObj(&t, g_capture, kCapW, kCapH, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&t, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    textured_tev(&t);
    quad(0, 300, (float)kCapW, 300.0f + kCapH, 0.0f, GXColor{255, 255, 255, 255}, true);  // samples the GPU copy
    check(GXPortCopyToMemory(g_capture, sizeof g_capture) == GX_TRUE, "read back while a picture is recorded");
    check_capture(g_capture, 1.0, "read-back capture (interpolation on)");
    finish_frame();
    const int yellow = intensity(255, 255, 0);
    expect(80, 350, yellow, yellow, yellow, 1, "the recorded picture drew the copy");
    vtx_pos_clr_tex(false);
    color_only_tev();
    begin_scene("copy_to_memory_interp_next");
    finish_frame();
    render::set_interpolation(false);
    check(render::resources().textures == textures, "the copy's texture is given back after the recordings");
  }
  return 0;
}

// Development: the read-back's cost (docs/RENDERER.md "Copies read by the CPU"): the capture copy at the internal
// resolution `scale`, the ultrawide option's wider EFB at `wide` (0: none) and the display aspect `aspect`, five
// read-backs, the median wall time of GXPortCopyToMemory (the GPU round trip, the reduction and the encoding).
void bench_one(int scale, float wide, float aspect) {
  render::set_internal_scale(scale);
  render::set_wide_aspect(wide);
  std::vector<double> ms;
  for (int i = 0; i < 6; i++) {
    draw_capture_frame("copy_to_memory_bench");
    render::set_display_aspect(aspect);
    copy_capture(g_capture);
    quad(0, 0, 64, 64, 0.0f, GXColor{1, 2, 3, 255});  // (a draw after the copy, as the game's next frame has)
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = GXPortCopyToMemory(g_capture, sizeof g_capture) == GX_TRUE;
    const auto t1 = std::chrono::steady_clock::now();
    check(ok, "bench read-back");
    if (i > 0) ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());  // (the first: warm-up)
    render::set_display_aspect(4.0f / 3.0f);
    GXCopyDisp(g_xfb[0], GX_TRUE);  // (the frame ends; its picture is not read back: not needed here)
    render::present(false);
  }
  std::sort(ms.begin(), ms.end());
  const int sx = render::internal_scale_x100() / 100, sy = render::internal_scale_y_x100() / 100;
  std::printf("copy-to-memory bench %s, scale %d, %.2f:1 (copy texture %dx%d): read-back %.3f ms median of %zu "
              "(min %.3f, max %.3f)\n",
              render::backend_name(), scale, aspect, kCapW * sx, kCapH * sy, ms[ms.size() / 2], ms.size(), ms.front(),
              ms.back());
}

int run_copy_to_memory_bench() {
  ortho_2d();
  bench_one(3, 0.0f, 16.0f / 9.0f);
  bench_one(6, 32.0f / 9.0f, 32.0f / 9.0f);
  render::set_wide_aspect(0.0f);
  render::set_internal_scale(1);
  return 0;
}
