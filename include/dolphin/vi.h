/* Video interface: frame presentation and retrace timing. Natively: the window / swapchain. */
#ifndef DOLPHIN_VI_H
#define DOLPHIN_VI_H

#include "dolphin/types.h"
#include "dolphin/gx.h"

DOLPHIN_EXTERN_C_BEGIN

#define VI_NTSC 0
#define VI_PAL 1
#define VI_MPAL 2
#define VI_DEBUG 3
#define VI_DEBUG_PAL 4
#define VI_EURGB60 5

#define VI_INTERLACE 0
#define VI_NON_INTERLACE 1
#define VI_PROGRESSIVE 2

#define VI_TVMODE(format, interlace) (((format) << 2) + (interlace))

typedef enum VITVMode {
    VI_TVMODE_NTSC_INT = VI_TVMODE(VI_NTSC, VI_INTERLACE),
    VI_TVMODE_NTSC_DS = VI_TVMODE(VI_NTSC, VI_NON_INTERLACE),
    VI_TVMODE_NTSC_PROG = VI_TVMODE(VI_NTSC, VI_PROGRESSIVE),
    VI_TVMODE_PAL_INT = VI_TVMODE(VI_PAL, VI_INTERLACE),
    VI_TVMODE_PAL_DS = VI_TVMODE(VI_PAL, VI_NON_INTERLACE),
    VI_TVMODE_EURGB60_INT = VI_TVMODE(VI_EURGB60, VI_INTERLACE),
    VI_TVMODE_EURGB60_DS = VI_TVMODE(VI_EURGB60, VI_NON_INTERLACE),
    VI_TVMODE_MPAL_INT = VI_TVMODE(VI_MPAL, VI_INTERLACE),
    VI_TVMODE_MPAL_DS = VI_TVMODE(VI_MPAL, VI_NON_INTERLACE)
} VITVMode;

typedef enum VIXFBMode {
    VI_XFBMODE_SF = 0,
    VI_XFBMODE_DF
} VIXFBMode;

#define VI_FIELD_ABOVE 1
#define VI_FIELD_BELOW 0

typedef void (*VIRetraceCallback)(u32 retraceCount);

void VIInit(void);
void VIConfigure(const GXRenderModeObj* rm);
void VIFlush(void);
void VIWaitForRetrace(void);
void VISetNextFrameBuffer(void* fb);
void VISetBlack(BOOL black);
u32 VIGetRetraceCount(void);
u32 VIGetNextField(void);
u32 VIGetTvFormat(void);
u32 VIGetDTVStatus(void);
VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback callback);
VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback callback);

/* Port extension (not console API): the shape (width / height) of the screen the game's picture is
 * meant for. The console's video output has no such setting: a game's 16:9 mode renders an anamorphic
 * picture into the usual frame (the same 640 pixels wide) and a 16:9 TV stretches it. Natively the
 * presentation shows the display copy at this aspect, fitted into the window with black bars, and frame
 * dumps are widened the same way (docs/RENDERER.md "Display aspect"). 4:3 until the game sets another
 * one (F-Zero GX: prog.c init_system, from its screen mode). Values that are not > 0 are ignored. */
void VISetDisplayAspect(f32 aspect);

/* Port extension (not console API): the aspect (width / height) of the player's screen when the port's ultrawide
 * option asks for a picture wider than the game's own 16:9 (docs/WIDESCREEN.md), else 0 (the option is off: the game
 * runs exactly as on the console). The game widens its race scenes to it while its own Wide Screen mode is on
 * (prog.c prog_port_wide_frame); nothing of the game's state depends on it. */
f32 VIGetTargetAspect(void);
/* Port extension: where the race HUD's left and right groups go in a widened picture (docs/WIDESCREEN.md): 0 = the
 * game's 16:9 layout in the middle of the screen (default), 1 = moved out by the whole extra width (at the screen's
 * edges, as far from them as on a 16:9 screen); values between move them part of the way. */
f32 VIGetHudSpread(void);
/* Port extension: TRUE once after the port's ultrawide option asked for the game's own Wide Screen mode (the player
 * chose an aspect ratio wider than 16:9, docs/WIDESCREEN.md "The game's Wide Screen option"), else FALSE; the request
 * is cleared by this call. The game asks only where it may change its screen mode (prog.c
 * prog_port_screen_mode_request) and switches through its own path, as its OPTIONS > Screen Mode page does. Never set
 * in runs without the port's settings (headless and scripted runs, unless an input script's in-game menu changes the
 * aspect ratio). */
BOOL VITakeWideScreenRequest(void);
/* Port extension (0.4.0): TRUE only with the development switch --lod-costs measured. The game
 * measures how long each machine model takes to draw at a race's start (car.c car_models_measure_lod) and lowers the
 * models' detail when the sum is over its budget; on the PC those times are the PC's, so the race would change with the
 * PC (and its random numbers with them). The port stores 0 for every machine (as every virtual-time run measures
 * anyway), unless this is TRUE: then the measured times, as 0.3.0 did. */
BOOL VIGetLodCostsMeasured(void);
/* Port extension (0.5.0): keeps the start-up logo on screen as long as on the console. The console's start-up
 * (main.dol boot_show_logo) shows the Nintendo / SEGA logo for 5 frames between busy loops, then reads the string
 * table and the loader module from the disc, decrypts and unpacks the main program and links it, all while its single
 * frame buffer keeps showing the logo; the port has no busy loops (boot_burn_time) and no loader, so the logo would
 * pass in a few retraces. This presents the last picture again at each of the retraces the application set (the
 * measured difference in a player's real-time run, 0 in deterministic and scripted runs: src/port/vi/vi_port.h
 * set_boot_logo_hold), waiting for each; with 0 it returns at once. */
void VIHoldBootLogo(void);

DOLPHIN_EXTERN_C_END

#endif
