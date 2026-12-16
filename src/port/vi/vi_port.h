// Host-side hooks of the VI module (set by the application).
#pragma once

#include <functional>

#include "dolphin/gx.h"
#include "dolphin/os.h"

namespace fzgx::port::vi {

// Called on the main game thread at every VIWaitForRetrace; returns false when the user closed
// the window. The application pumps SDL events here.
void set_event_pump(std::function<bool()> pump);

// Called at a retrace when the game has handed a new frame to the VI (GXCopyDisp + VIFlush);
// `black` = VISetBlack is active. The application forwards to the renderer's present().
void set_presenter(std::function<void(bool black)> present);

// Development tools: `fn` is called right after each presentation (the movie player's A/V sync log).
void add_present_observer(void (*fn)());

// The time (now() ticks) of the next retrace, at which the frame the game is drawing now is presented (if the game
// finishes it in time). The movie player picks the frame for the audio heard then.
OSTime next_retrace_time();

// The display retraces so far (the count VIGetRetraceCount gives the game). Any thread: the stall catcher records it
// with each picture (src/app/stall.cpp: a stall in which the retraces kept coming is the game's own loading pause).
u32 retrace_count();

const GXRenderModeObj& render_mode();

// The aspect (width / height) the game wants its picture shown at (VISetDisplayAspect; 4/3 until set).
// The application passes it to the renderer's presentation and widens frame dumps by aspect / (4/3).
float display_aspect();
constexpr float kAspect4x3 = 4.0f / 3.0f;

// The ultrawide option (docs/WIDESCREEN.md): the aspect of the player's screen the game's race scenes are widened to
// (VIGetTargetAspect); 0 = off (the default: the game as on the console). Until the settings set it, the development
// environment variable FZGX_ASPECT gives the start value ("21:9", "32:9", "64:27" or a number such as 2.37; values
// not above 16:9 mean off). Any thread; takes effect at the game's next frame.
void set_target_aspect(float aspect);
float target_aspect();
// The ultrawide option asks for the game's own Wide Screen mode (docs/WIDESCREEN.md "The game's Wide Screen option"):
// the application calls this when the player's aspect ratio is wider than 16:9 at the start of a player's run, when
// the player picks such an aspect in the launcher or the in-game menu, and when an "auto" window becomes wider than
// 16:9. The game takes the request at its next point where it may switch its screen mode (VITakeWideScreenRequest,
// prog.c prog_port_screen_mode_request). Any thread.
void request_wide_screen();
// The HUD placement of the ultrawide option (VIGetHudSpread): 0 = the 16:9 layout in the middle (default) .. 1 = the
// left / right HUD groups at the screen edges. Development start value: FZGX_HUD_SPREAD (a number 0..1).
void set_hud_spread(float spread);
float hud_spread();
// Development (--lod-costs measured; VIGetLodCostsMeasured): the machines' draw times measured at a race's start are
// stored as measured (0.3.0), instead of 0 (the default). Set before the game starts.
void set_lod_costs_measured(bool measured);
bool lod_costs_measured();
// The start-up logo's hold (VIHoldBootLogo): the retraces the Nintendo / SEGA logo stays on screen after the game's own
// logo frames, presented again at each of them. The application sets it before the game starts: the measured
// difference to the console in a player's real-time run, 0 (the default) in headless, scripted, --frames, virtual-time
// runs and the launcher's test mode, the development switch --boot-logo-hold N or an input script's
// "!boot-logo-hold=N" in any run (the rule: src/app/boot_logo_hold.h).
void set_boot_logo_hold(u32 retraces);
u32 boot_logo_hold();

}  // namespace fzgx::port::vi
