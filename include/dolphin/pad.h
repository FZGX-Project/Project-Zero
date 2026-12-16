/* Controllers. Natively: SDL3 gamepads and the keyboard, mapped to four GameCube controller ports
 * (src/port/pad, docs/INPUT_AND_SAVES.md). */
#ifndef DOLPHIN_PAD_H
#define DOLPHIN_PAD_H

#include "dolphin/si.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define PAD_MAX_CONTROLLERS 4
#define PAD_CHAN0 0
#define PAD_CHAN1 1
#define PAD_CHAN2 2
#define PAD_CHAN3 3

#define PAD_CHAN0_BIT 0x80000000u
#define PAD_CHAN1_BIT 0x40000000u
#define PAD_CHAN2_BIT 0x20000000u
#define PAD_CHAN3_BIT 0x10000000u

#define PAD_BUTTON_LEFT 0x0001
#define PAD_BUTTON_RIGHT 0x0002
#define PAD_BUTTON_DOWN 0x0004
#define PAD_BUTTON_UP 0x0008
#define PAD_TRIGGER_Z 0x0010
#define PAD_TRIGGER_R 0x0020
#define PAD_TRIGGER_L 0x0040
#define PAD_USE_ORIGIN 0x0080
#define PAD_BUTTON_A 0x0100
#define PAD_BUTTON_B 0x0200
#define PAD_BUTTON_X 0x0400
#define PAD_BUTTON_Y 0x0800
#define PAD_BUTTON_MENU 0x1000
#define PAD_BUTTON_START 0x1000

#define PAD_ERR_NONE 0
#define PAD_ERR_NO_CONTROLLER (-1)
#define PAD_ERR_NOT_READY (-2)
#define PAD_ERR_TRANSFER (-3)

#define PAD_MOTOR_STOP 0
#define PAD_MOTOR_RUMBLE 1
#define PAD_MOTOR_STOP_HARD 2

/* Analog report modes: which values arrive with 8-bit and which with 4-bit precision.
 * The game selects mode 3 (sticks and triggers at 8 bits, analog A/B not reported). */
#define PAD_MODE_0 0
#define PAD_MODE_1 1
#define PAD_MODE_2 2
#define PAD_MODE_3 3
#define PAD_MODE_4 4
#define PAD_MODE_5 5
#define PAD_MODE_6 6
#define PAD_MODE_7 7

/* 12 bytes per controller, four in a row (PADRead fills PAD_MAX_CONTROLLERS entries). */
typedef struct PADStatus {
    u16 button;
    s8 stickX;      /* origin-relative; full deflection along an axis is about +-87 */
    s8 stickY;
    s8 substickX;   /* C-stick: about +-74 */
    s8 substickY;
    u8 triggerLeft; /* analog travel 0..255; PAD_TRIGGER_L is the digital click at full press */
    u8 triggerRight;
    u8 analogA;
    u8 analogB;
    s8 err;         /* PAD_ERR_* */
} PADStatus;

BOOL PADInit(void);
/* Re-detects the ports in `mask` (PAD_CHANn_BIT) and takes their current position as origin
 * (within a small tolerance natively). The game resets every port that reports
 * PAD_ERR_NO_CONTROLLER. Returns TRUE. */
BOOL PADReset(u32 mask);
BOOL PADRecalibrate(u32 mask);
/* Fills status[0..3]. Unconnected ports: err = PAD_ERR_NO_CONTROLLER and all values 0.
 * Returns the PAD_CHANn_BIT mask of ports whose controller can rumble. */
u32 PADRead(PADStatus* status);
/* Console dead zone / gate clamping (main.dol 0x8001C1F0 is PADClamp: octagonal gate). */
void PADClamp(PADStatus* status);
void PADClampCircle(PADStatus* status);
void PADControlMotor(s32 chan, u32 command);
void PADControlAllMotors(const u32* commandArray);
void PADSetAnalogMode(u32 mode);

DOLPHIN_EXTERN_C_END

#endif
