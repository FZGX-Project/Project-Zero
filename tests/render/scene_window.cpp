// test_gx_scene --window (0.4.0; docs/RENDERER.md "The window's picture"): the picture in the window - scaling (smooth,
// smooth and even = area, sharp), sharpening and brightness (render.h set_presentation) - read with
// render::read_window_rgba, which composes the last presented picture for a window of a given size exactly as a
// present does (headless too). And "--present-bench" (development, no ctest: what the window passes cost). Included by
// test_gx_scene.cpp at the end of its helpers (it uses them); not compiled on its own.
//
// With FZGX_TEST_DUMP every window picture the window passes draw is written as w_<name>.png too (ctest
// render_gx_scene_window_gl_same compares Vulkan's with OpenGL's: the same, byte for byte).

// ---- helpers --------------------------------------------------------------------------------------------------------

struct WinPic {
  std::vector<uint8_t> px;
  int w = 0, h = 0;
  const uint8_t* at(int x, int y) const { return &px[((size_t)y * w + x) * 4]; }
  // Rec. 709 luma (as present.frag), 0..1
  double luma(int x, int y) const {
    const uint8_t* p = at(x, y);
    return (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
  }
};

// The window's picture at ww x wh as read_window_rgba composes it.
WinPic window_pic(int ww, int wh, const std::string& name) {
  WinPic p;
  const bool ok = render::read_window_rgba(ww, wh, p.px, p.w, p.h);
  char msg[200];
  std::snprintf(msg, sizeof msg, "%s: read_window_rgba gives the %dx%d window's picture", name.c_str(), ww, wh);
  check(ok && p.w == ww && p.h == wh && p.px.size() == (size_t)ww * wh * 4, msg);
  if (!ok || p.px.size() != (size_t)ww * wh * 4) {
    p.w = ww, p.h = wh;
    p.px.assign((size_t)ww * wh * 4, 0);
    return p;
  }
  // (the window passes' pictures only: the blit of the defaults is the GPU driver's own filtering, which differs
  // between the graphics APIs by a level here and there, as in every version before 0.4.0)
  const render::Presentation now = render::presentation();
  const bool passes = now.filter == render::ScaleFilter::Area || now.sharpen_pct > 0 || now.brightness != 0;
  if (const char* dir = std::getenv("FZGX_TEST_DUMP"); dir && passes) {
    const std::string file = std::string(dir) + "/w_" + name + ".png";
    render::write_png(file, p.px.data(), p.w, p.h);
  }
  return p;
}

void set_window_options(render::ScaleFilter f, int sharpen, int brightness) {
  render::Presentation p;
  p.filter = f;
  p.sharpen_pct = sharpen;
  p.brightness = brightness;
  render::set_presentation(p);
}

// The picture's rectangle in a ww x wh window (the renderer's rule: the shown aspect, black bars).
void picture_rect(int ww, int wh, int& dx, int& dy, int& dw, int& dh) {
  const float aspect = render::last_frame_aspect();
  dw = ww, dh = wh;
  if ((float)dw / (float)dh > aspect)
    dw = (int)((float)dh * aspect + 0.5f);
  else
    dh = (int)((float)dw / aspect + 0.5f);
  dx = (ww - dw) / 2, dy = (wh - dh) / 2;
}

// Every pixel outside the picture's rectangle is black.
void check_bars(const WinPic& p, const char* what) {
  int dx, dy, dw, dh, bad = 0;
  picture_rect(p.w, p.h, dx, dy, dw, dh);
  for (int y = 0; y < p.h; y++)
    for (int x = 0; x < p.w; x++) {
      if (x >= dx && x < dx + dw && y >= dy && y < dy + dh) continue;
      const uint8_t* c = p.at(x, y);
      if (c[0] || c[1] || c[2]) bad++;
    }
  char msg[200];
  std::snprintf(msg, sizeof msg, "%s: the bars around the %dx%d picture at (%d,%d) are black (%d pixels are not)", what,
                dw, dh, dx, dy, bad);
  check(bad == 0, msg);
}

// The brightness curve of present.frag (8-bit in, 8-bit out).
int brightened(int v, int brightness) {
  if (brightness == 0) return v;
  const double e = 1.0 / std::pow(1.5, brightness / 50.0);
  return (int)std::lround(255.0 * std::pow(v / 255.0, e));
}

void expect_window(const WinPic& p, int x, int y, int r, int g, int b, int tol, const char* what) {
  checks++;
  const uint8_t* c = p.at(x, y);
  if (std::abs(c[0] - r) > tol || std::abs(c[1] - g) > tol || std::abs(c[2] - b) > tol) {
    std::fprintf(stderr, "[%s] %s: window pixel (%d,%d) = (%d,%d,%d), expected (%d,%d,%d)\n", g_scene.c_str(), what, x,
                 y, c[0], c[1], c[2], r, g, b);
    failures++;
  }
}

void use_scale(int scale) {
  render::set_internal_scale(scale);
  g_scale = scale;
  g_scale_x = render::internal_scale_x100() / 100;
}

// ---- 1. where the picture goes, every option, and back off ---------------------------------------------------------

void window_layout_scene() {
  use_scale(2);  // a 1280 x 960 display copy
  begin_scene("window_layout");
  vtx_pos_clr_tex(false);
  color_only_tev();
  const GXColor q[4] = {{200, 40, 40, 255}, {40, 200, 40, 255}, {40, 40, 200, 255}, {220, 200, 60, 255}};
  quad(0, 0, 320, 240, 0.0f, q[0]);
  quad(320, 0, 640, 240, 0.0f, q[1]);
  quad(0, 240, 320, 480, 0.0f, q[2]);
  quad(320, 240, 640, 480, 0.0f, q[3]);
  // edges for the passes to work on, off the window pixels' boundaries in every window size of the scene (at odd EFB
  // columns and rows: the smooth blit and area would give the same picture for edges at the half or the whole of a
  // window pixel)
  quad(300.3f, 220.3f, 337.3f, 257.3f, 0.0f, GXColor{255, 255, 255, 255});
  finish_frame();
  struct Mode {
    const char* name;
    render::ScaleFilter f;
    int sharpen, brightness;
  };
  const Mode modes[] = {{"area", render::ScaleFilter::Area, 0, 0},
                        {"sharp", render::ScaleFilter::Nearest, 0, 0},
                        {"sharpen50", render::ScaleFilter::Bilinear, 50, 0},
                        {"bright20", render::ScaleFilter::Bilinear, 0, 20},
                        {"dark35", render::ScaleFilter::Nearest, 0, -35},
                        {"all", render::ScaleFilter::Area, 60, 20}};
  for (const auto& size : {std::pair<int, int>{2560, 1080}, {1280, 720}, {800, 600}}) {
    const int ww = size.first, wh = size.second;
    int dx, dy, dw, dh;
    picture_rect(ww, wh, dx, dy, dw, dh);
    char name[96];
    std::snprintf(name, sizeof name, "default_%dx%d", ww, wh);
    set_window_options(render::ScaleFilter::Bilinear, 0, 0);
    const WinPic def = window_pic(ww, wh, name);
    check_bars(def, name);
    // the middle of each quadrant: the quadrant's colour, exactly
    const int cx[2] = {dx + dw / 8, dx + dw * 7 / 8}, cy[2] = {dy + dh / 8, dy + dh * 7 / 8};
    for (int i = 0; i < 4; i++)
      expect_window(def, cx[i & 1], cy[i >> 1], q[i].r, q[i].g, q[i].b, 0, name);
    for (const Mode& m : modes) {
      std::snprintf(name, sizeof name, "%s_%dx%d", m.name, ww, wh);
      set_window_options(m.f, m.sharpen, m.brightness);
      const WinPic p = window_pic(ww, wh, name);
      check_bars(p, name);
      for (int i = 0; i < 4; i++)
        expect_window(p, cx[i & 1], cy[i >> 1], brightened(q[i].r, m.brightness), brightened(q[i].g, m.brightness),
                      brightened(q[i].b, m.brightness), m.brightness ? 1 : 0, name);
      if (m.f == render::ScaleFilter::Nearest && m.brightness == 0) continue;  // (the blit, with the other filter)
      char msg[160];
      std::snprintf(msg, sizeof msg, "%s: the option changes the window's picture", name);
      check(p.px != def.px, msg);
    }
    // everything off again: the picture of the defaults, byte for byte
    set_window_options(render::ScaleFilter::Bilinear, 0, 0);
    std::snprintf(name, sizeof name, "off_%dx%d", ww, wh);
    const WinPic off = window_pic(ww, wh, name);
    std::snprintf(name, sizeof name, "off_%dx%d: switched off, the picture of the defaults byte for byte", ww, wh);
    check(off.px == def.px, name);
  }
}

// ---- 2. smooth and even (area) --------------------------------------------------------------------------------------

// Downscaling 1.5 times (a 3840 x 1344 race picture in a 2560 x 1080 window): thin lines one EFB
// pixel wide at every place against the window's pixels. With area each line keeps the same total brightness (flat
// within a few levels: every EFB pixel counts the same); the bilinear blit weights them unevenly (0.75 / 0.5 of a
// pixel). Upscaling 2.25 times: at most one pixel between two flat source colours at each boundary.
void window_area_scene() {
  use_scale(3);  // 1920 x 1440: a 1280 x 960 window is exactly 1.5 times smaller
  begin_scene("window_area");
  vtx_pos_clr_tex(false);
  color_only_tev();
  const int kLines = 30;
  for (int k = 0; k < kLines; k++) {  // one EFB pixel wide, at the 3 places inside a native pixel in turn
    const float x = 20.0f + 20.0f * (float)k + (float)(k % 3) / 3.0f;
    quad(x, 100, x + 1.0f / 3.0f, 300, 0.0f, GXColor{255, 255, 255, 255});
  }
  finish_frame();
  const auto energies = [&](const WinPic& p, double& lo, double& hi, double& mean) {
    lo = 1e9, hi = -1e9, mean = 0;
    const int y = 400;  // (native row 200)
    for (int k = 0; k < kLines; k++) {
      const int c = 60 + 60 * k + (k % 3);  // the line's EFB column
      const int mid = (int)(c / 1.5);
      double e = 0;
      for (int x = mid - 3; x <= mid + 3; x++) e += p.at(x, y)[0] - 10;  // (above the clear colour's red 10)
      lo = std::min(lo, e), hi = std::max(hi, e), mean += e / kLines;
    }
  };
  double lo, hi, mean;
  char msg[200];
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
  energies(window_pic(1280, 960, "area_lines_smooth"), lo, hi, mean);
  std::printf("window area: smooth (bilinear blit): the lines' brightness %.0f .. %.0f\n", lo, hi);
  std::snprintf(msg, sizeof msg, "smooth: the bilinear blit weights the lines unevenly (%.0f .. %.0f)", lo, hi);
  check(hi - lo > 8, msg);
  set_window_options(render::ScaleFilter::Area, 0, 0);
  energies(window_pic(1280, 960, "area_lines"), lo, hi, mean);
  std::printf("window area: area: the lines' brightness %.0f .. %.0f (mean %.1f, expected %.1f)\n", lo, hi, mean,
              245.0 / 1.5);
  std::snprintf(msg, sizeof msg, "area: every line keeps its brightness (%.0f .. %.0f, at most 3 apart)", lo, hi);
  check(hi - lo <= 3, msg);
  std::snprintf(msg, sizeof msg, "area: a line's brightness is spread over the window, not lost (mean %.1f)", mean);
  check(std::fabs(mean - 245.0 / 1.5) <= 2.0, msg);

  // upscaling: 640 x 480 into 1440 x 1080
  use_scale(1);
  begin_scene("window_area_up");
  vtx_pos_clr_tex(false);
  color_only_tev();
  const GXColor a{200, 40, 40, 255}, b{40, 40, 200, 255};
  for (int x = 0; x < 640; x += 7) quad((float)x, 0, (float)std::min(x + 7, 640), 480, 0.0f, (x / 7) % 2 ? b : a);
  finish_frame();
  // the longest run of pixels in the middle row that are neither colour (within 1 level), and how many runs
  const auto mixed_runs = [&](const WinPic& p, int& longest, int& runs) {
    longest = runs = 0;
    int run = 0;
    for (int x = 0; x < p.w; x++) {
      const uint8_t* c = p.at(x, 540);
      const bool pure = (std::abs(c[0] - a.r) <= 1 && std::abs(c[2] - a.b) <= 1) ||
                        (std::abs(c[0] - b.r) <= 1 && std::abs(c[2] - b.b) <= 1);
      if (!pure) {
        if (run++ == 0) runs++;
        longest = std::max(longest, run);
      } else {
        run = 0;
      }
    }
  };
  int longest, runs;
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
  mixed_runs(window_pic(1440, 1080, "area_up_smooth"), longest, runs);
  std::printf("window area: upscaled 2.25 times, smooth: %d mixed runs, the longest %d pixels\n", runs, longest);
  check(longest >= 2, "upscaled, smooth: the bilinear blit blends over two pixels or more at a boundary");
  set_window_options(render::ScaleFilter::Area, 0, 0);
  mixed_runs(window_pic(1440, 1080, "area_up"), longest, runs);
  std::printf("window area: upscaled 2.25 times, area: %d mixed runs, the longest %d pixels\n", runs, longest);
  std::snprintf(msg, sizeof msg, "upscaled, area: at most one pixel between the colours at a boundary (longest %d)",
                longest);
  check(longest <= 1 && runs > 0, msg);
}

// ---- 3. sharpening --------------------------------------------------------------------------------------------------

// A flat grey picture with a soft step (100 -> 200 over four pixels) and a thin line (200 on 100), shown 1:1. The
// sharpening raises the contrast of the line and the step more with more strength, never leaves a pixel's luma outside
// its neighbourhood's range plus the allowed overshoot (no halos), and leaves flat areas exactly as they are.
void window_sharpen_scene() {
  use_scale(1);
  begin_scene("window_sharpen");
  vtx_pos_clr_tex(false);
  color_only_tev();
  const auto grey = [](int v) { return GXColor{(uint8_t)v, (uint8_t)v, (uint8_t)v, 255}; };
  quad(0, 0, 640, 480, 0.0f, grey(100));
  quad(300, 40, 301, 440, 0.0f, grey(125));
  quad(301, 40, 302, 440, 0.0f, grey(150));
  quad(302, 40, 303, 440, 0.0f, grey(175));
  quad(303, 40, 400, 440, 0.0f, grey(200));
  quad(500, 40, 501, 440, 0.0f, grey(200));
  finish_frame();
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
  const WinPic off = window_pic(640, 480, "sharpen_off");
  const auto line_contrast = [](const WinPic& p) {
    return p.at(500, 240)[0] - (p.at(499, 240)[0] + p.at(501, 240)[0]) / 2;
  };
  const auto step_range = [](const WinPic& p) {
    int lo = 255, hi = 0;
    for (int x = 292; x < 312; x++) lo = std::min(lo, (int)p.at(x, 240)[0]), hi = std::max(hi, (int)p.at(x, 240)[0]);
    return hi - lo;
  };
  int last_line = line_contrast(off), last_step = step_range(off);
  std::printf("window sharpening: off: the line's contrast %d, the step's range %d\n", last_line, last_step);
  char msg[240];
  for (int s : {25, 50, 100}) {
    char name[48];
    std::snprintf(name, sizeof name, "sharpen%d", s);
    set_window_options(render::ScaleFilter::Bilinear, s, 0);
    const WinPic p = window_pic(640, 480, name);
    // flat areas (every pixel and its neighbours alike) unchanged, byte for byte
    int changed_flat = 0, halos = 0;
    for (int y = 1; y < 479; y++)
      for (int x = 1; x < 639; x++) {
        const double c = off.luma(x, y), n[4] = {off.luma(x, y - 1), off.luma(x, y + 1), off.luma(x - 1, y),
                                                  off.luma(x + 1, y)};
        double lo = c, hi = c;
        for (double v : n) lo = std::min(lo, v), hi = std::max(hi, v);
        if (hi == lo) {
          if (std::memcmp(p.at(x, y), off.at(x, y), 3) != 0) changed_flat++;
          continue;
        }
        const double over = 0.1 * s / 100.0 * (hi - lo), out = p.luma(x, y);
        if (out < lo - over - 1.0 / 255.0 || out > hi + over + 1.0 / 255.0) halos++;
      }
    std::snprintf(msg, sizeof msg, "sharpening %d %%: flat areas unchanged (%d pixels changed)", s, changed_flat);
    check(changed_flat == 0, msg);
    std::snprintf(msg, sizeof msg,
                  "sharpening %d %%: no pixel outside its neighbourhood's range plus the overshoot (%d are: halos)", s,
                  halos);
    check(halos == 0, msg);
    const int line = line_contrast(p), step = step_range(p);
    std::printf("window sharpening: %d %%: the line's contrast %d, the step's range %d\n", s, line, step);
    std::snprintf(msg, sizeof msg, "sharpening %d %%: the line's contrast grows (%d, before %d)", s, line, last_line);
    check(line > last_line, msg);
    std::snprintf(msg, sizeof msg, "sharpening %d %%: the step's range does not shrink (%d, before %d)", s, step,
                  last_step);
    check(step >= last_step, msg);
    last_line = line, last_step = step;
  }
  std::snprintf(msg, sizeof msg, "sharpening 100 %%: the step is crisper than without (range %d, without %d)",
                last_step, step_range(off));
  check(last_step > step_range(off), msg);
  // with area scaling and a downscale too (that window): flat areas still unchanged
  set_window_options(render::ScaleFilter::Area, 0, 0);
  const WinPic area = window_pic(800, 600, "sharpen_area_off");
  set_window_options(render::ScaleFilter::Area, 60, 0);
  const WinPic area_s = window_pic(800, 600, "sharpen_area60");
  check(std::memcmp(area.at(100, 300), area_s.at(100, 300), 3) == 0, "area + sharpening: a flat area unchanged");
  check(area.px != area_s.px, "area + sharpening: the picture is sharpened");
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
  check(window_pic(640, 480, "sharpen_off_again").px == off.px, "sharpening switched off: the picture of before");
}

// ---- 4. brightness --------------------------------------------------------------------------------------------------

// A grey ramp 0..255 shown 1:1: black and white stay, the ramp stays in order, each level within 1 of the formula, the
// middle brighter (+) or darker (-).
void window_brightness_scene() {
  use_scale(1);
  begin_scene("window_brightness");
  vtx_pos_clr_tex(false);
  color_only_tev();
  for (int k = 0; k < 256; k++)
    quad(64.0f + 2.0f * k, 100, 66.0f + 2.0f * k, 380, 0.0f, GXColor{(uint8_t)k, (uint8_t)k, (uint8_t)k, 255});
  finish_frame();
  char msg[200];
  for (int b : {20, 50, -20, -50}) {
    char name[48];
    std::snprintf(name, sizeof name, "brightness%+d", b);
    set_window_options(render::ScaleFilter::Bilinear, 0, b);
    const WinPic p = window_pic(640, 480, name);
    int off_formula = 0, not_grey = 0, out_of_order = 0, prev = -1;
    for (int k = 0; k < 256; k++) {
      const uint8_t* c = p.at(65 + 2 * k, 240);
      if (std::abs(c[0] - brightened(k, b)) > 1) off_formula++;
      if (c[1] != c[0] || c[2] != c[0]) not_grey++;
      if (c[0] < prev) out_of_order++;
      prev = c[0];
    }
    const int black = p.at(65, 240)[0], white = p.at(65 + 2 * 255, 240)[0], mid = p.at(65 + 2 * 128, 240)[0];
    std::printf("window brightness %+d: 0 -> %d, 128 -> %d (formula %d), 255 -> %d\n", b, black, mid,
                brightened(128, b), white);
    std::snprintf(msg, sizeof msg, "brightness %+d: black stays black, white white (%d, %d)", b, black, white);
    check(black == 0 && white == 255, msg);
    std::snprintf(msg, sizeof msg, "brightness %+d: every level within 1 of the formula (%d are not)", b, off_formula);
    check(off_formula == 0, msg);
    std::snprintf(msg, sizeof msg, "brightness %+d: grey stays grey, in order (%d, %d)", b, not_grey, out_of_order);
    check(not_grey == 0 && out_of_order == 0, msg);
    std::snprintf(msg, sizeof msg, "brightness %+d: the middle grey moves the right way (%d)", b, mid);
    check(b > 0 ? mid > 128 : mid < 128, msg);
  }
  // with black bars (a wider window): they stay black
  set_window_options(render::ScaleFilter::Area, 0, 50);
  check_bars(window_pic(1280, 480, "brightness_bars"), "brightness +50 with bars");
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
}

int run_window_scenes() {
  render::set_copy_filter(false);  // (display copies without the console's deflicker filter)
  ortho_2d();
  window_layout_scene();
  window_area_scene();
  window_sharpen_scene();
  window_brightness_scene();
  use_scale(1);
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
  return 0;
}

// ---- "--present-bench" (development, no ctest; docs/RENDERER.md "The window's picture", costs) ----------------------
// What each window option costs per presented picture: read_window_rgba composes the picture for a window of the given
// size (the same commands as a present) and reads it back; blocks of 12 with the option and 12 with the defaults (the
// blit) alternate, 6 of each after 5 to settle; the medians of the blocks' times per picture are compared. GPU: the
// frames' GPU time (Vulkan's timestamps; OpenGL has none for these frames: 0), wall: the whole call (the readback's
// wait included, the same in both).
int run_present_bench() {
  render::set_copy_filter(false);
  render::set_timing(true);
  struct Copy {
    const char* name;
    float wide;  // render::set_wide_aspect (0: 4:3)
  };
  for (const Copy& cp : {Copy{"4:3", 0.0f}, Copy{"21:9", 2.37f}}) {
    render::set_wide_aspect(cp.wide);
    use_scale(3);
    draw_bench_scene(true);
    int cw = 0, ch = 0;
    {
      std::vector<uint8_t> tmp;
      render::read_last_frame_rgba(tmp, cw, ch);
    }
    struct Mode {
      const char* name;
      render::ScaleFilter f;
      int sharpen, brightness;
    };
    for (const auto& win : {std::pair<int, int>{2560, 1080}, {3840, 2160}}) {
      for (const Mode& m : {Mode{"area", render::ScaleFilter::Area, 0, 0},
                            Mode{"sharpening 50", render::ScaleFilter::Bilinear, 50, 0},
                            Mode{"brightness +20", render::ScaleFilter::Bilinear, 0, 20},
                            Mode{"area + sharpening + brightness", render::ScaleFilter::Area, 50, 20}}) {
        std::vector<double> gpu[2], wall[2];
        std::vector<uint8_t> px;
        int w = 0, h = 0;
        for (int block = 0; block < 12; block++) {
          const int on = block & 1;
          set_window_options(on ? m.f : render::ScaleFilter::Bilinear, on ? m.sharpen : 0, on ? m.brightness : 0);
          for (int i = 0; i < 5; i++) render::read_window_rgba(win.first, win.second, px, w, h);
          const render::Timing a = render::timing();
          const auto t0 = std::chrono::steady_clock::now();
          for (int i = 0; i < 12; i++) render::read_window_rgba(win.first, win.second, px, w, h);
          const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          const render::Timing b = render::timing();
          gpu[on].push_back((double)(b.gpu_ns - a.gpu_ns) / 1e6 / 12.0);
          wall[on].push_back(ms / 12.0);
        }
        for (auto* v : {&gpu[0], &gpu[1], &wall[0], &wall[1]}) std::sort(v->begin(), v->end());
        const auto med = [](const std::vector<double>& v) { return (v[2] + v[3]) / 2; };
        std::printf("present bench %s, copy %dx%d (%s) -> window %dx%d, %s: GPU %.3f -> %.3f ms (%+.3f), wall %.3f -> "
                    "%.3f ms (%+.3f)\n",
                    render::backend_name(), cw, ch, cp.name, win.first, win.second, m.name, med(gpu[0]), med(gpu[1]),
                    med(gpu[1]) - med(gpu[0]), med(wall[0]), med(wall[1]), med(wall[1]) - med(wall[0]));
        std::fflush(stdout);
      }
    }
  }
  set_window_options(render::ScaleFilter::Bilinear, 0, 0);
  render::set_wide_aspect(0.0f);
  use_scale(1);
  return 0;
}
