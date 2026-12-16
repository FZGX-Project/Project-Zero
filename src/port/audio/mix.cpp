// MIX natively: per-voice levels (input, fader, pan, surround pan, aux sends) turned into AX
// parameter-block volumes with one-frame ramps, following the console library of this game's SDK
// generation (measured from the game's copy: channel state machine, dB rules, ramp-by-1/160 deltas).
#include <cmath>
#include <cstring>
#include <initializer_list>

#include "dolphin/ai.h"
#include "dolphin/ax.h"
#include "dolphin/mix.h"
#include "dolphin/os.h"

namespace {

// Channel flags above the user mode bits (MIX_MODE_*).
constexpr u32 kUpdateInput = 0x10000000;  // input level changed: recompute the target
constexpr u32 kRampInput = 0x20000000;    // input ramp running: make the target current next frame
constexpr u32 kUpdateMix = 0x40000000;    // a mix level changed: recompute the targets
constexpr u32 kRampMix = 0x80000000;      // mix ramp running: make the targets current next frame

struct Level {
  u16 cur;     // volume written to the voice this frame
  u16 target;  // volume reached at the end of the ramp
};

struct Channel {
  AXVPB* axvpb;
  u32 mode;
  int input, auxA, auxB, pan, span, fader;
  int l, r, f, b;    // pan attenuations (0.1 dB)
  int l1, r1;        // Dolby Pro Logic II rear attenuations
  Level v;           // input -> voice envelope volume
  Level vL, vR, vS;  // main buses
  Level vAL, vAR, vAS;
  Level vBL, vBR, vBS;
};

Channel g_channels[AX_MAX_VOICES];
u32 g_sound_mode = MIX_SOUND_MODE_STEREO;
int g_dvd_fader_current = 0, g_dvd_fader_target = 0;

// 0.1 dB -> 1.15 volume: floor(32768 * 10^(dB / 200)), unity is 0x7FFF; -90.4 dB and below is
// silence, +6 dB and above saturates at 0xFF64.
u16 g_volume[964];
// Equal-power pan law: round(200 * log10(sqrt(1 - i / 127))) in 0.1 dB, the last entry is silence.
int g_pan[128];

// Dolby Pro Logic II pan attenuations (0.1 dB), from the console library's tables.
const s16 kDpl2Front[128] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, -1, -1,
    -1, -1, -2, -2, -2, -2, -3, -3, -3, -4, -4, -4, -5, -5, -6, -6,
    -6, -7, -7, -8, -8, -9, -9, -10, -11, -11, -12, -12, -13, -14, -14, -15,
    -16, -17, -17, -18, -19, -20, -21, -21, -22, -23, -24, -25, -26, -27, -28, -29,
    -30, -31, -32, -34, -35, -36, -37, -38, -40, -41, -42, -44, -45, -47, -48, -50,
    -52, -53, -55, -57, -58, -60, -62, -64, -66, -68, -70, -73, -75, -77, -80, -82,
    -85, -88, -90, -93, -96, -100, -103, -106, -110, -114, -118, -122, -126, -131, -136, -141,
    -146, -152, -159, -166, -173, -181, -190, -201, -212, -225, -241, -261, -286, -321, -381, -960,
};

const s16 kDpl2Rear[128] = {
    -61, -61, -60, -59, -59, -58, -58, -57, -56, -56, -55, -55, -54, -53, -53, -52,
    -52, -51, -50, -50, -49, -49, -48, -48, -47, -47, -46, -46, -45, -45, -44, -44,
    -43, -43, -42, -42, -41, -41, -40, -40, -39, -39, -38, -38, -38, -37, -37, -36,
    -36, -35, -35, -35, -34, -34, -33, -33, -32, -32, -32, -31, -31, -31, -30, -30,
    -29, -29, -29, -28, -28, -28, -27, -27, -27, -26, -26, -26, -25, -25, -25, -24,
    -24, -24, -23, -23, -23, -22, -22, -22, -21, -21, -21, -20, -20, -20, -20, -19,
    -19, -19, -18, -18, -18, -18, -17, -17, -17, -17, -16, -16, -16, -16, -15, -15,
    -15, -15, -14, -14, -14, -14, -13, -13, -13, -13, -13, -12, -12, -12, -12, -11,
};

void init_tables() {
  for (int i = 0; i < 964; i++) {
    const double v = std::floor(32768.0 * std::pow(10.0, (i - 904) / 200.0));
    g_volume[i] = static_cast<u16>(v > 65535.0 ? 65535.0 : v);
  }
  g_volume[904] = 0x7FFF;
  for (int i = 0; i < 127; i++)
    g_pan[i] = static_cast<int>(std::floor(200.0 * std::log10(std::sqrt(1.0 - i / 127.0)) + 0.5));
  g_pan[127] = -904;
}

u16 volume(int db) {
  if (db <= -904) return 0;
  if (db >= 60) return 0xFF64;
  return g_volume[db + 904];
}

Channel* channel(AXVPB* p) { return &g_channels[p->index]; }

void set_pan(Channel* c) {
  const int pan = c->pan, span = c->span;
  if (g_sound_mode == MIX_SOUND_MODE_DPL2) {
    c->l = kDpl2Front[pan];
    c->r = kDpl2Front[127 - pan];
    c->f = kDpl2Front[127 - span];
    c->b = kDpl2Front[span];
    c->l1 = kDpl2Rear[127 - pan];
    c->r1 = kDpl2Rear[pan];
  } else {
    c->l = g_pan[pan];
    c->r = g_pan[127 - pan];
    c->f = g_pan[127 - span];
    c->b = g_pan[span];
  }
}

// Computes the bus volumes from the levels into `Level::*field` (cur at init, target on update).
// Returns the extra mixerCtrl bits of the sound mode.
u16 compute_mix(Channel* c, u16 Level::*field) {
  const bool preA = c->mode & MIX_MODE_AUXA_PREFADER, preB = c->mode & MIX_MODE_AUXB_PREFADER;
  const int fa = c->fader, fA = preA ? 0 : fa, fB = preB ? 0 : fa;
  switch (g_sound_mode) {
    case MIX_SOUND_MODE_MONO:
      c->vL.*field = volume(fa + c->f);
      c->vR.*field = volume(fa + c->f);
      c->vS.*field = volume(fa + c->b - 30);
      c->vAL.*field = volume(fA + c->auxA + c->f);
      c->vAR.*field = volume(fA + c->auxA + c->f);
      c->vAS.*field = volume(fA + c->auxA + c->b - 30);
      c->vBL.*field = volume(fB + c->auxB + c->f);
      c->vBR.*field = volume(fB + c->auxB + c->f);
      c->vBS.*field = volume(fB + c->auxB + c->b - 30);
      return 0;
    case MIX_SOUND_MODE_DPL2:
      // aux B is not a send in this mode: its L/R carry the rear channels
      c->vL.*field = volume(fa + c->l + c->f);
      c->vR.*field = volume(fa + c->r + c->f);
      c->vBL.*field = volume(fa + c->l1 + c->b);
      c->vBR.*field = volume(fa + c->r1 + c->b);
      c->vAL.*field = volume(fA + c->auxA + c->l + c->f);
      c->vAR.*field = volume(fA + c->auxA + c->r + c->f);
      c->vAS.*field = volume(fA + c->auxA + c->l1 + c->b);
      c->vBS.*field = volume(fA + c->auxA + c->r1 + c->b);
      return AX_PB_MIXCTRL_B_DPL2;
    default:  // stereo, surround
      c->vL.*field = volume(fa + c->l + c->f);
      c->vR.*field = volume(fa + c->r + c->f);
      c->vS.*field = volume(fa + c->b - 30);
      c->vAL.*field = volume(fA + c->auxA + c->l + c->f);
      c->vAR.*field = volume(fA + c->auxA + c->r + c->f);
      c->vAS.*field = volume(fA + c->auxA + c->b - 30);
      c->vBL.*field = volume(fB + c->auxB + c->l + c->f);
      c->vBR.*field = volume(fB + c->auxB + c->r + c->f);
      c->vBS.*field = volume(fB + c->auxB + c->b - 30);
      return 0;
  }
}

// Writes one bus volume and its per-sample ramp; returns the mixerCtrl bits it needs.
u16 put(u16& vol, u16& delta, const Level& lv, u16 on_bit, u16 ramp_bit) {
  vol = lv.cur;
  delta = static_cast<u16>((static_cast<int>(lv.target) - static_cast<int>(lv.cur)) / 160);
  u16 c = 0;
  if (vol) c |= on_bit;
  if (delta) c |= ramp_bit;
  return c;
}

void write_mix(Channel* c, u16 ctrl) {
  AXPBMIX& m = c->axvpb->pb.mix;
  ctrl |= put(m.vL, m.vDeltaL, c->vL, AX_PB_MIXCTRL_L, AX_PB_MIXCTRL_RAMP);
  ctrl |= put(m.vR, m.vDeltaR, c->vR, AX_PB_MIXCTRL_R, AX_PB_MIXCTRL_RAMP);
  ctrl |= put(m.vAuxAL, m.vDeltaAuxAL, c->vAL, AX_PB_MIXCTRL_A_L, AX_PB_MIXCTRL_A_LR_RAMP);
  ctrl |= put(m.vAuxAR, m.vDeltaAuxAR, c->vAR, AX_PB_MIXCTRL_A_R, AX_PB_MIXCTRL_A_LR_RAMP);
  ctrl |= put(m.vAuxBL, m.vDeltaAuxBL, c->vBL, AX_PB_MIXCTRL_B_L, AX_PB_MIXCTRL_B_LR_RAMP);
  ctrl |= put(m.vAuxBR, m.vDeltaAuxBR, c->vBR, AX_PB_MIXCTRL_B_R, AX_PB_MIXCTRL_B_LR_RAMP);
  ctrl |= put(m.vAuxBS, m.vDeltaAuxBS, c->vBS, AX_PB_MIXCTRL_B_S, AX_PB_MIXCTRL_B_S_RAMP);
  ctrl |= put(m.vS, m.vDeltaS, c->vS, AX_PB_MIXCTRL_S, AX_PB_MIXCTRL_RAMP);
  ctrl |= put(m.vAuxAS, m.vDeltaAuxAS, c->vAS, AX_PB_MIXCTRL_A_S, AX_PB_MIXCTRL_A_S_RAMP);
  c->axvpb->pb.mixerCtrl = ctrl;
  c->axvpb->sync |= AX_SYNC_USER_MIX | AX_SYNC_USER_MIXCTRL;
}

int clamp_pan(int v) { return v < 0 ? 0 : v > 127 ? 127 : v; }

}  // namespace

extern "C" {

void MIXInit(void) {
  init_tables();
  for (Channel& c : g_channels) {
    std::memset(&c, 0, sizeof c);
    c.mode = kUpdateMix | kUpdateInput;
    c.input = 0;
    c.auxA = c.auxB = -960;
    c.fader = 0;
    c.pan = 64;
    c.span = 127;
    set_pan(&c);
  }
  g_dvd_fader_current = g_dvd_fader_target = 0;
  g_sound_mode = MIX_SOUND_MODE_STEREO;
}

void MIXQuit(void) {}

void MIXSetSoundMode(u32 mode) { g_sound_mode = mode; }
u32 MIXGetSoundMode(void) { return g_sound_mode; }

void MIXInitChannel(AXVPB* axvpb, u32 mode, int input, int auxA, int auxB, int pan, int span, int fader) {
  Channel* c = channel(axvpb);
  c->axvpb = axvpb;
  c->mode = mode & 7;
  c->input = input;
  c->auxA = auxA;
  c->auxB = auxB;
  c->pan = clamp_pan(pan);  // port: the console indexed its tables unchecked
  c->span = clamp_pan(span);
  c->fader = fader;
  set_pan(c);
  c->v.cur = (c->mode & MIX_MODE_MUTE) ? 0 : volume(input);
  c->v.target = c->v.cur;
  const u16 ctrl = compute_mix(c, &Level::cur);
  for (Level* lv : {&c->vL, &c->vR, &c->vS, &c->vAL, &c->vAR, &c->vAS, &c->vBL, &c->vBR, &c->vBS})
    lv->target = lv->cur;  // no ramp at the start
  const BOOL level = OSDisableInterrupts();
  axvpb->pb.ve.currentVolume = c->v.cur;
  axvpb->pb.ve.currentDelta = 0;
  axvpb->sync |= AX_SYNC_USER_VE;
  write_mix(c, ctrl);
  OSRestoreInterrupts(level);
}

void MIXReleaseChannel(AXVPB* axvpb) { channel(axvpb)->axvpb = nullptr; }

void MIXResetControls(AXVPB* p) {
  Channel* c = channel(p);
  c->mode &= ~static_cast<u32>(MIX_MODE_AUXA_PREFADER | MIX_MODE_AUXB_PREFADER | MIX_MODE_MUTE);
  c->input = 0;
  c->auxA = c->auxB = -960;
  c->pan = 64;
  c->span = 127;
  c->fader = 0;
  set_pan(c);
  c->mode |= kUpdateMix | kUpdateInput;
}

void MIXSetInput(AXVPB* p, int dB) {
  Channel* c = channel(p);
  c->input = dB;
  c->mode |= kUpdateInput;
}
void MIXAdjustInput(AXVPB* p, int dB) { MIXSetInput(p, channel(p)->input + dB); }
int MIXGetInput(AXVPB* p) { return channel(p)->input; }

void MIXAuxAPostFader(AXVPB* p) {
  Channel* c = channel(p);
  c->mode = (c->mode & ~static_cast<u32>(MIX_MODE_AUXA_PREFADER)) | kUpdateMix;
}
void MIXAuxAPreFader(AXVPB* p) { channel(p)->mode |= MIX_MODE_AUXA_PREFADER | kUpdateMix; }
BOOL MIXAuxAIsPostFader(AXVPB* p) { return (channel(p)->mode & MIX_MODE_AUXA_PREFADER) ? FALSE : TRUE; }
void MIXSetAuxA(AXVPB* p, int dB) {
  Channel* c = channel(p);
  c->auxA = dB;
  c->mode |= kUpdateMix;
}
void MIXAdjustAuxA(AXVPB* p, int dB) { MIXSetAuxA(p, channel(p)->auxA + dB); }
int MIXGetAuxA(AXVPB* p) { return channel(p)->auxA; }

void MIXAuxBPostFader(AXVPB* p) {
  Channel* c = channel(p);
  c->mode = (c->mode & ~static_cast<u32>(MIX_MODE_AUXB_PREFADER)) | kUpdateMix;
}
void MIXAuxBPreFader(AXVPB* p) { channel(p)->mode |= MIX_MODE_AUXB_PREFADER | kUpdateMix; }
BOOL MIXAuxBIsPostFader(AXVPB* p) { return (channel(p)->mode & MIX_MODE_AUXB_PREFADER) ? FALSE : TRUE; }
void MIXSetAuxB(AXVPB* p, int dB) {
  if (g_sound_mode == MIX_SOUND_MODE_DPL2) return;  // aux B carries the rear channels
  Channel* c = channel(p);
  c->auxB = dB;
  c->mode |= kUpdateMix;
}
void MIXAdjustAuxB(AXVPB* p, int dB) { MIXSetAuxB(p, channel(p)->auxB + dB); }
int MIXGetAuxB(AXVPB* p) { return channel(p)->auxB; }

void MIXSetPan(AXVPB* p, int pan) {
  Channel* c = channel(p);
  c->pan = clamp_pan(pan);
  set_pan(c);
  c->mode |= kUpdateMix;
}
void MIXAdjustPan(AXVPB* p, int pan) { MIXSetPan(p, channel(p)->pan + pan); }
int MIXGetPan(AXVPB* p) { return channel(p)->pan; }

void MIXSetSPan(AXVPB* p, int span) {
  Channel* c = channel(p);
  c->span = clamp_pan(span);
  set_pan(c);
  c->mode |= kUpdateMix;
}
void MIXAdjustSPan(AXVPB* p, int span) { MIXSetSPan(p, channel(p)->span + span); }
int MIXGetSPan(AXVPB* p) { return channel(p)->span; }

void MIXMute(AXVPB* p) { channel(p)->mode |= MIX_MODE_MUTE | kUpdateInput; }
void MIXUnMute(AXVPB* p) {
  Channel* c = channel(p);
  c->mode = (c->mode & ~static_cast<u32>(MIX_MODE_MUTE)) | kUpdateInput;
}
BOOL MIXIsMute(AXVPB* p) { return (channel(p)->mode & MIX_MODE_MUTE) ? TRUE : FALSE; }

void MIXSetFader(AXVPB* p, int dB) {
  Channel* c = channel(p);
  c->fader = dB;
  c->mode |= kUpdateMix;
}
void MIXAdjustFader(AXVPB* p, int dB) { MIXSetFader(p, channel(p)->fader + dB); }
int MIXGetFader(AXVPB* p) { return channel(p)->fader; }

void MIXSetDvdStreamFader(int step) { g_dvd_fader_target = step < 0 ? 0 : step > 49 ? 49 : step; }
int MIXGetDvdStreamFader(void) { return g_dvd_fader_target; }

// Called from the AX frame callback: advances the input and mix ramps of every channel.
void MIXUpdateSettings(void) {
  for (Channel& ch : g_channels) {
    Channel* c = &ch;
    AXVPB* vpb = c->axvpb;
    if (!vpb) continue;
    bool input_changed = false, mix_changed = false;
    u16 ctrl = g_sound_mode == MIX_SOUND_MODE_DPL2 ? AX_PB_MIXCTRL_B_DPL2 : 0;
    if (c->mode & kRampInput) {
      input_changed = true;
      c->v.cur = c->v.target;
      c->mode &= ~kRampInput;
    }
    if (c->mode & kUpdateInput) {
      c->v.target = (c->mode & MIX_MODE_MUTE) ? 0 : volume(c->input);
      input_changed = true;
      c->mode = (c->mode & ~kUpdateInput) | kRampInput;
    }
    if (c->mode & kRampMix) {
      mix_changed = true;
      for (Level* lv : {&c->vL, &c->vR, &c->vS, &c->vAL, &c->vAR, &c->vAS, &c->vBL, &c->vBR, &c->vBS})
        lv->cur = lv->target;
      c->mode &= ~kRampMix;
    }
    if (c->mode & kUpdateMix) {
      ctrl = compute_mix(c, &Level::target);
      mix_changed = true;
      c->mode = (c->mode & ~kUpdateMix) | kRampMix;
    }
    if (input_changed) {
      vpb->pb.ve.currentVolume = c->v.cur;
      vpb->pb.ve.currentDelta = static_cast<s16>((static_cast<int>(c->v.target) - static_cast<int>(c->v.cur)) / 160);
      vpb->sync |= AX_SYNC_USER_VE;
    }
    if (mix_changed) write_mix(c, ctrl);
  }
  // DVD audio stream fader (not used by this game): one step per frame towards the target.
  static const u8 kStreamVolume[50] = {0,  1,  1,  1,  1,  1,  1,  2,  2,  2,  2,  3,   3,   4,   4,   5,   5,
                                       6,  7,  8,  9,  10, 11, 12, 14, 16, 18, 20,  22,  25,  28,  32,  36,  40,
                                       45, 50, 57, 64, 71, 80, 90, 101, 113, 127, 143, 160, 180, 202, 227, 255};
  if (g_dvd_fader_target != g_dvd_fader_current) {
    g_dvd_fader_current += g_dvd_fader_target > g_dvd_fader_current ? 1 : -1;
    AISetStreamVolLeft(kStreamVolume[g_dvd_fader_current]);
    AISetStreamVolRight(kStreamVolume[g_dvd_fader_current]);
  }
}

}  // extern "C"
