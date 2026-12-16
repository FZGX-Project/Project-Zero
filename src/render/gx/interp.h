// Frame interpolation, the recording side used by the GX front end (docs/FRAMERATE.md; host API in render.h
// "Frame interpolation", game tags in gx.h GXPortInterp*). While interpolation is on, every backend operation of a
// game picture (draws with their vertices and uniform blocks, EFB clears, EFB copies) is recorded until the display
// copy that ends the picture, together with the camera and object transforms the game tagged. render.h
// present_interpolated() replays the newest recording with transforms interpolated towards the one before it. While
// interpolation is off nothing is recorded and every hook below is a test of one flag.
#pragma once

#include "../backend.h"

namespace fzgx::render::gx::interp {

extern bool g_recording;  // interpolation on: record the operations of the current picture
extern void (*g_pacing_hook)();  // render.h set_pacing_hook: called after each draw batch of the game

void record_draw(const DrawCall& dc);
void record_clear(const Rect& r, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24);
void record_copy_tex(const EfbCopy& c, TexId id);
// The shadow pass (0.4.0, gx_state.cpp): Backend::begin_pass(mult, r) (mult > 1) or end_pass (mult 0) at this point.
void record_pass(int mult, const Rect& r);
// A display copy ends the current picture's recording (the clear that may follow belongs to the next picture).
void record_copy_disp(const EfbCopy& c, const void* xfb);
// Texture destruction while recordings may still draw with the texture: kept until no recording uses it. Returns
// false when the caller should destroy it now (interpolation off).
bool defer_destroy(TexId id);
// The texture an EFB copy `c` may overwrite in place (the game copies to the same place again): while a recorded picture
// samples it (the newest finished one, or the one being recorded), another one - a texture of the same size the game
// freed earlier, or 0 (make a new one) - so that the replays still see what the picture saw.
TexId copy_reuse(TexId old, const EfbCopy& c);
// Drops the recordings (and destroys what they kept): all textures are about to be destroyed.
void drop_recordings();

}  // namespace fzgx::render::gx::interp
