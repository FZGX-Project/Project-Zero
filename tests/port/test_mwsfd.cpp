// Native Sofdec player (include/cri/cri_mwsfd.h, src/port/cri/mwsfd.cpp): the frame conversion into the game's GX
// textures on synthetic planes, then (with FZGX_DATA=<extracted folder>) a whole movie of the disc: header, tags,
// audio, every frame in order on the audio clock. FZGX_TEST_DUMP=<dir> writes some frames as PNG (converted to RGB
// from the textures the game gets). "test_mwsfd device" (ctest mwsfd_device) plays a movie through the null audio
// device instead: A/V sync with the output latency of a sound card, a pause and a stall of the game thread.
// "test_mwsfd realtime [sdl] [seconds]" is a manual check in real time (not a ctest: it depends on the machine's
// load): see test_movie_realtime.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "audio/audio_port.h"
#include "cri/cri_mwsfd.h"
#include "cri/mwsfd_internal.h"
#include "dolphin/ax.h"
#include "dolphin/dvd.h"
#include "dolphin/gx.h"
#include "dolphin/os.h"
#include "dolphin/vi.h"
#include "extract.h"
#include "gx/texdecode.h"
#include "port.h"
#include "render.h"

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

namespace tex = fzgx::render::tex;

// Planes of 24x12 (stride 32 / 16 like the macroblock-aligned planes of the decoder) through the conversion and back
// through the renderer's texture decoder: every luma texel and every chroma pair lands where the GX layout says.
static void test_convert() {
  const int w = 24, h = 12, ys = 32, cs = 16;
  std::vector<u8> y(ys * 16), cb(cs * 8), cr(cs * 8);
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < ys; i++) y[j * ys + i] = static_cast<u8>(i * 7 + j * 13);
  for (int j = 0; j < 8; j++)
    for (int i = 0; i < cs; i++) {
      cb[j * cs + i] = static_cast<u8>(100 + i * 5 + j);
      cr[j * cs + i] = static_cast<u8>(30 + i + j * 9);
    }
  std::vector<u8> ybuf(tex::level_bytes(GX_TF_I8, w, h)), cbuf(tex::level_bytes(GX_TF_IA8, w / 2, h / 2));
  mwsfd_convert_y84c44(y.data(), ys, cb.data(), cr.data(), cs, w, h, ybuf.data(), cbuf.data());
  std::vector<u8> rgba(w * h * 4);
  CHECK(tex::decode(GX_TF_I8, ybuf.data(), w, h, rgba.data()));
  int bad = 0;
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) bad += rgba[(j * w + i) * 4] != y[j * ys + i];
  CHECK(bad == 0);
  std::vector<u8> crgba((w / 2) * (h / 2) * 4);
  CHECK(tex::decode(GX_TF_IA8, cbuf.data(), w / 2, h / 2, crgba.data()));
  bad = 0;
  for (int j = 0; j < h / 2; j++)
    for (int i = 0; i < w / 2; i++) {
      const u8* p = &crgba[(j * (w / 2) + i) * 4];
      bad += p[0] != cr[j * cs + i] || p[3] != cb[j * cs + i];  // intensity Cr, alpha Cb
    }
  CHECK(bad == 0);
}

// The picture the movie module's TEV stages make of the two textures (BT.601), for the PNG dumps.
static void write_frame_png(const std::string& path, const std::vector<u8>& ybuf, const std::vector<u8>& cbuf, int w,
                            int h) {
  std::vector<u8> yr(w * h * 4), cr((w / 2) * (h / 2) * 4), out(w * h * 4);
  tex::decode(GX_TF_I8, ybuf.data(), w, h, yr.data());
  tex::decode(GX_TF_IA8, cbuf.data(), w / 2, h / 2, cr.data());
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      const double Y = 1.164 * (yr[(j * w + i) * 4] - 16.0);
      const u8* c = &cr[((j / 2) * (w / 2) + i / 2) * 4];
      const double V = c[0] - 128.0, U = c[3] - 128.0;
      const double rgb[3] = {Y + 1.596 * V, Y - 0.391 * U - 0.813 * V, Y + 2.018 * U};
      for (int k = 0; k < 3; k++)
        out[(j * w + i) * 4 + k] = static_cast<u8>(std::lround(std::fmin(255, std::fmax(0, rgb[k]))));
      out[(j * w + i) * 4 + 3] = 255;
    }
  fzgx::render::write_png(path, out.data(), w, h);
}

// Luma steps across 8x8 block edges against steps inside the blocks (row by row): about 1 for a picture, several times
// more for a wrongly decoded one (blocks of unrelated levels).
static double blockiness(const std::vector<u8>& ybuf, int w, int h) {
  std::vector<u8> rgba(w * h * 4);
  tex::decode(GX_TF_I8, ybuf.data(), w, h, rgba.data());
  double edge = 0, inner = 0;
  int ne = 0, ni = 0;
  for (int j = 0; j < h; j++)
    for (int i = 1; i < w; i++) {
      const int d = std::abs(rgba[(j * w + i) * 4] - rgba[(j * w + i - 1) * 4]);
      if (i % 8 == 0) {
        edge += d;
        ne++;
      } else {
        inner += d;
        ni++;
      }
    }
  return (edge / ne + 0.5) / (inner / ni + 0.5);
}

// A movie of the disc played in virtual time (the audio service and the retraces run at the safe point of every game
// frame): header, CRI tags and audio as expected, every frame comes once and in order, the movie lasts its length
// (the longer of the video and the audio), the player ends; two frames must look like pictures (11-bit intra DC
// precision decoded right).
struct MovieSpec {
  const char* path;
  int width, height, frames;
  u32 audio_rate;
  double seconds;  // the length of the movie
  int check[2];    // frames whose blockiness is checked (and dumped with FZGX_TEST_DUMP)
};

static void test_movie(const MovieSpec& m, const char* dump) {
  MwsfdInitPrm iprm = {};
  iprm.vhz = 59.94f;
  iprm.disp_cycle = 1;
  iprm.disp_latency = 1;
  mwPlyInitSfdFx(&iprm);
  MwsfdCrePrm cprm = {};
  cprm.ftype = 1;
  CHECK(mwPlyCalcWorkCprmSfd(&cprm) > 0);
  MWPLY ply = mwPlyCreateSofdec(&cprm);
  CHECK(ply != nullptr && ply->vtbl != nullptr);
  if (!ply) return;
  auto* p = reinterpret_cast<SofdecPlayer*>(ply);
  CHECK(ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_STOP);
  ply->vtbl->StartFname(ply, m.path);
  CHECK(ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYING);
  int w = 0, h = 0;
  CHECK(mwsfd_frame_size(p, &w, &h) && w == m.width && h == m.height);
  CHECK(mwPlyGetTotalFrm(ply) == m.frames);
  CHECK(mwsfd_audio_rate(p) == m.audio_rate);

  std::vector<u8> ybuf(tex::level_bytes(GX_TF_I8, m.width, m.height));
  std::vector<u8> cbuf(tex::level_bytes(GX_TF_IA8, m.width / 2, m.height / 2));
  MwsfdFrmObj frm = {};
  int frames = 0, order_errors = 0, last = -1, game_frames = 0;
  while (ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYING && game_frames < 200000) {
    mwPlyGetCurFrm(ply, &frm);
    CHECK(frm.fps == 29970);
    if (frm.bufadr) {
      if (frm.frame != last + 1) order_errors++;
      last = frm.frame;
      frames++;
      mwPlyFxCnvFrmY84C44(ply, &frm, ybuf.data(), cbuf.data());
      mwPlyRelCurFrm(ply);
      if (frm.frame == m.check[0] || frm.frame == m.check[1]) {
        const double b = blockiness(ybuf, m.width, m.height);
        std::printf("%s frame %d: blockiness %.2f\n", m.path, frm.frame, b);
        CHECK(b < 1.6);
        if (dump) {
          std::string name = m.path;
          name = std::string(dump) + "/" + name.substr(name.rfind('/') + 1) + "_" + std::to_string(frm.frame) + ".png";
          write_frame_png(name, ybuf, cbuf, m.width, m.height);
        }
      }
    }
    fzgx::port::advance_virtual_time(OS_TIMER_CLOCK / 60);  // one game frame
    fzgx::port::safe_point();
    game_frames++;
  }
  std::printf("%s: %d frames shown, last %d, %d game frames (%.1f s)\n", m.path, frames, last, game_frames,
              game_frames / 60.0);
  CHECK(ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYEND);
  CHECK(order_errors == 0);
  CHECK(frames == m.frames && last == m.frames - 1);
  CHECK(std::fabs(game_frames / 60.0 - m.seconds) < 0.5);
  ply->vtbl->Destroy(ply);
  mwPlyFinishSfdFx();
}

// The device path: the output goes through the null device (a sound card clocked by console time), so the mixer
// runs ~60 ms ahead of the speaker. A game loop like the movie module's: at each retrace the frame handed out in the
// game frame before is presented and must be the frame of the audio at the speaker; a pause freezes picture and sound
// and both go on together; a stall of the game thread (1 s without safe points: the device runs dry) makes the movie
// wait, without losing audio or getting out of sync.
static void test_movie_device(const char* path, int total_frames, double audio_seconds) {
  constexpr OSTime kRetrace = OSTime(OS_TIMER_CLOCK) * 1001 / 60000;
  constexpr int kPauseAt = 600, kPauseFrames = 120, kStallAt = 1200;
  MwsfdInitPrm iprm = {};
  iprm.vhz = 59.94f;
  mwPlyInitSfdFx(&iprm);
  MwsfdCrePrm cprm = {};
  MWPLY ply = mwPlyCreateSofdec(&cprm);
  auto* p = reinterpret_cast<SofdecPlayer*>(ply);
  ply->vtbl->StartFname(ply, path);
  CHECK(ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYING);
  MwsfdFrmObj frm = {};
  int shown = -1, presents = 0, right = 0, order_errors = 0, skips = 0, game_frame = 0;
  double before_stall = -1.0, after_stall = -1.0;
  const double t0 = static_cast<double>(fzgx::port::now()) / OS_TIMER_CLOCK;
  bool paused = false;
  while (ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYING && game_frame < 10000) {
    // the game frame: the movie module's event asks for the frame, then the game waits for the retrace
    if (game_frame == kPauseAt || game_frame == kPauseAt + kPauseFrames) {
      paused = game_frame == kPauseAt;
      ply->vtbl->Pause(ply, paused ? 1 : 0);
    }
    mwPlyGetCurFrm(ply, &frm);
    if (frm.bufadr) {
      if (frm.frame <= shown) order_errors++;
      if (frm.frame > shown + 1) skips++;
      shown = frm.frame;
    }
    if (game_frame == kStallAt) {
      before_stall = mwsfd_heard_time(p);
      fzgx::port::advance_virtual_time(OS_TIMER_CLOCK);  // the game thread is busy for 1 s
    }
    fzgx::port::advance_virtual_time(kRetrace);
    fzgx::port::safe_point();  // the retrace (the frame is presented) and the audio
    game_frame++;
    if (game_frame == kStallAt + 1) after_stall = mwsfd_heard_time(p);
    // what is on the screen against the audio at the speaker (not while the picture is frozen by the pause and the
    // sound already mixed plays out: up to 4 retraces after it; not in the last second, where AGS has only sound)
    const bool pause_tail = game_frame > kPauseAt && game_frame <= kPauseAt + kPauseFrames + 4;
    const double heard = mwsfd_heard_time(p);
    if (shown >= 0 && !pause_tail && heard < total_frames * 1000.0 / frm.fps) {
      presents++;
      if (static_cast<int>(std::floor(heard * frm.fps / 1000.0)) == shown) right++;
    }
  }
  const double length = static_cast<double>(fzgx::port::now()) / OS_TIMER_CLOCK - t0;
  std::printf(
      "%s via the null device: %d frames, last %d, right frame at %d of %d presents, %d skips, heard %.3f s "
      "before the stall and %.3f s after it, ended after %.2f s\n",
      path, total_frames, shown, right, presents, skips, before_stall, after_stall, length);
  CHECK(ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYEND);
  CHECK(order_errors == 0 && shown == total_frames - 1);
  CHECK(skips <= 2);  // the frames whose sound played out of the device buffers after the pause / in the stall
  CHECK(right >= presents - 2);  // the right frame on the screen (but around the stall)
  CHECK(after_stall >= before_stall && after_stall - before_stall < 0.1);  // no audio lost in the stall
  // the movie lasts its audio, the pause and the stall (and starts with the output latency)
  CHECK(std::fabs(length - (audio_seconds + kPauseFrames * 1001.0 / 60000.0 + 1.0)) < 0.25);
  ply->vtbl->Destroy(ply);
  mwPlyFinishSfdFx();
}

// Manual real-time check: the game loop of the movie module (wait for the retrace, at which the frame handed out
// before is presented; ask for the next frame) for `seconds` of a movie in real time, with the audio through the null
// device or ("sdl") through the sound card path of the audio output on SDL's silent "dummy" driver. Prints the offset
// of the presented frame against the audio at the speaker (audio time - middle of the frame; > 0: the picture is late)
// and the share of presents with the right frame.
static void test_movie_realtime(const char* path, double seconds) {
  MwsfdInitPrm iprm = {};
  iprm.vhz = 59.94f;
  mwPlyInitSfdFx(&iprm);
  MwsfdCrePrm cprm = {};
  MWPLY ply = mwPlyCreateSofdec(&cprm);
  auto* p = reinterpret_cast<SofdecPlayer*>(ply);
  ply->vtbl->StartFname(ply, path);
  MwsfdFrmObj frm = {};
  int shown = -1, presents = 0, right = 0, skips = 0;
  double sum = 0, lo = 1e9, hi = -1e9, last_heard = 0, max_step = 0;
  const OSTime end = fzgx::port::now() + static_cast<OSTime>(seconds * OS_TIMER_CLOCK);
  while (ply->vtbl->GetStat(ply) == MWSFD_PLY_STAT_PLAYING && fzgx::port::now() < end) {
    VIWaitForRetrace();
    const double heard = mwsfd_heard_time(p);
    if (shown >= 0) {
      const double offset = (heard - (shown + 0.5) * 1000.0 / frm.fps) * 1000.0;
      presents++;
      if (static_cast<int>(std::floor(heard * frm.fps / 1000.0)) == shown) right++;
      sum += offset;
      lo = std::min(lo, offset);
      hi = std::max(hi, offset);
      if (last_heard >= 0) max_step = std::max(max_step, heard - last_heard);
    }
    last_heard = shown >= 0 ? heard : -1.0;
    mwPlyGetCurFrm(ply, &frm);
    if (frm.bufadr) {
      if (frm.frame > shown + 1 && shown >= 0) skips++;
      shown = frm.frame;
    }
  }
  std::printf(
      "%s in real time (%s): %d presents, right frame %.1f %%, offset mean %.1f ms (min %.1f, max %.1f), "
      "%d skipped frames, largest audio step between retraces %.1f ms\n",
      path, fzgx::port::audio::output_device_active() ? "device" : "no device", presents,
      presents ? 100.0 * right / presents : 0.0, presents ? sum / presents : 0.0, lo, hi, skips, max_step * 1000.0);
  CHECK(presents > 0 && right >= presents * 9 / 10);
  ply->vtbl->Destroy(ply);
  mwPlyFinishSfdFx();
}

int main(int argc, char** argv) {
  const std::string mode = argc > 1 ? argv[1] : "";
  const bool device = mode == "device", realtime = mode == "realtime";
  const bool sdl = realtime && argc > 2 && std::string(argv[2]) == "sdl";
  test_convert();
  const char* data = std::getenv("FZGX_DATA");
  if (!data || !fzgx::data_folder_is_valid(data)) {
    std::printf("FZGX_DATA not set to a data folder: movie test skipped\n");
  } else {
    fzgx::port::InitOptions opt;
    opt.data_dir = data;
    opt.virtual_time = !realtime;
    opt.headless = !sdl;
    opt.arena_size = 1u << 20;
    fzgx::port::init(opt);
    DVDInit();
    VIInit();
    if (sdl) {  // the sound card path of the audio output, on SDL's driver that plays nothing
      SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
      if (!SDL_InitSubSystem(SDL_INIT_AUDIO) || std::string(SDL_GetCurrentAudioDriver()) != "dummy") {
        std::printf("SDL's dummy audio driver is not available\n");
        return 1;
      }
    } else if (device || realtime) {
      fzgx::port::audio::use_null_device();
    }
    AXInit();
    // story01A: 640x336, 1495 frames at 29.97 fps (CRI tags), 11-bit intra DC precision (TMPGEnc user data), ADX
    // 24000 Hz stereo; ending/AGS (a pilot's ending): 320x240, 930 frames, the audio 1 s longer than the video
    if (realtime) {
      const char* secs = argc > 2 ? argv[argc - 1] : "";
      test_movie_realtime("movie/story01A.sfd", std::atof(secs) > 0 ? std::atof(secs) : 20.0);
    } else if (device) {
      test_movie_device("movie/ending/AGS.sfd", 930, 768000 / 24000.0);
    } else {
      test_movie({"movie/story01A.sfd", 640, 336, 1495, 24000, 1495 / 29.97, {300, 900}},
                 std::getenv("FZGX_TEST_DUMP"));
      test_movie({"movie/ending/AGS.sfd", 320, 240, 930, 24000, 768000 / 24000.0, {100, 600}},
                 std::getenv("FZGX_TEST_DUMP"));
    }
  }
  std::printf("%s\n", failures ? "FAILED" : "ok");
  return failures ? 1 : 0;
}
