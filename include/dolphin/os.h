/* OS services as used by the game, implemented on the host by src/port/os. */
#ifndef DOLPHIN_OS_H
#define DOLPHIN_OS_H

#include <stdarg.h>

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

/* ---- time ---------------------------------------------------------------------------------
 * The game measures time in console timer ticks. The port keeps the same unit (bus clock / 4)
 * so all game constants stay valid. */
typedef s64 OSTime;
typedef u32 OSTick;

#define OS_BUS_CLOCK 162000000u
#define OS_CORE_CLOCK 486000000u
#define OS_TIMER_CLOCK (OS_BUS_CLOCK / 4)
#define OSTicksToCycles(ticks) (((ticks) * ((OS_CORE_CLOCK * 2) / OS_TIMER_CLOCK)) / 2)
#define OSTicksToSeconds(ticks) ((ticks) / OS_TIMER_CLOCK)
#define OSTicksToMilliseconds(ticks) ((ticks) / (OS_TIMER_CLOCK / 1000))
#define OSTicksToMicroseconds(ticks) (((ticks) * 8) / (OS_TIMER_CLOCK / 125000))
#define OSSecondsToTicks(sec) ((sec) * OS_TIMER_CLOCK)
#define OSMillisecondsToTicks(msec) ((msec) * (OS_TIMER_CLOCK / 1000))
#define OSMicrosecondsToTicks(usec) (((usec) * (OS_TIMER_CLOCK / 125000)) / 8)

typedef struct OSCalendarTime {
    int sec;
    int min;
    int hour;
    int mday;
    int mon;  /* 0-11 */
    int year;
    int wday;
    int yday;
    int msec;
    int usec;
} OSCalendarTime;

OSTime OSGetTime(void);
OSTick OSGetTick(void);
void OSTicksToCalendarTime(OSTime ticks, OSCalendarTime* td);

/* ---- init, reports, reset ---------------------------------------------------------------- */

void OSInit(void);
void OSReport(const char* msg, ...);
void OSVReport(const char* msg, va_list list);
/* OS_PANIC_KEEPS_CALLER (Linux): a call of OSPanic at the end of a function stays a call instead of becoming a jump
 * (a sibling call), so that function keeps its frame on the stack and a crash report's "where" names it, as the
 * Windows reports do. */
#if defined(__linux__) && defined(__clang__)
#define OS_PANIC_KEEPS_CALLER __attribute__((not_tail_called))
#else
#define OS_PANIC_KEEPS_CALLER
#endif
OS_PANIC_KEEPS_CALLER void OSPanic(const char* file, int line, const char* msg, ...);
#define OSHalt(msg) OSPanic(__FILE__, __LINE__, msg)

#define OS_RESET_RESTART 0
#define OS_RESET_HOTRESET 1
#define OS_RESET_SHUTDOWN 2
void OSResetSystem(int reset, u32 resetCode, BOOL forceMenu);
u32 OSGetResetCode(void);
BOOL OSGetResetSwitchState(void);

#define OS_SOUND_MODE_MONO 0u
#define OS_SOUND_MODE_STEREO 1u
u32 OSGetSoundMode(void);
void OSSetSoundMode(u32 mode);
u32 OSGetProgressiveMode(void);
void OSSetProgressiveMode(u32 on);

/* ---- memory arena ------------------------------------------------------------------------
 * The game carves its heaps out of one arena. Natively the arena is a block allocated at
 * start-up; addresses are ordinary host pointers. */
void* OSGetArenaHi(void);
void* OSGetArenaLo(void);
void OSSetArenaHi(void* addr);
void OSSetArenaLo(void* addr);
void* OSAllocFromArenaLo(u32 size, u32 align);
void* OSAllocFromArenaHi(u32 size, u32 align);
u32 OSGetPhysicalMemSize(void);
u32 OSGetConsoleSimulatedMemSize(void);

/* ---- interrupts (a global lock natively) -------------------------------------------------- */

BOOL OSDisableInterrupts(void);
BOOL OSEnableInterrupts(void);
BOOL OSRestoreInterrupts(BOOL level);

/* ---- caches (no-ops natively; the locked cache is plain scratch memory) -------------------- */

void DCFlushRange(void* addr, u32 nBytes);
void DCFlushRangeNoSync(void* addr, u32 nBytes);
void DCStoreRange(void* addr, u32 nBytes);
void DCInvalidateRange(void* addr, u32 nBytes);
void ICInvalidateRange(void* addr, u32 nBytes);
void LCEnable(void);
void LCDisable(void);
void* LCGetBase(void);  /* native addition: the 16 KB scratch area the game addressed at 0xE0000000 */
u32 LCLoadBlocks(void* destTag, void* srcAddr, u32 numBlocks);
u32 LCStoreBlocks(void* destAddr, void* srcTag, u32 numBlocks);
void LCQueueWait(u32 len);

/* ---- threads ----------------------------------------------------------------------------- */

typedef s32 OSPriority;
#define OS_PRIORITY_MIN 0
#define OS_PRIORITY_MAX 31
#define OS_THREAD_ATTR_DETACH 0x0001u

#ifdef FZGX_CONSOLE_LAYOUT /* only the layout tools (tools/test/state_log.py): the console library's size, 0x318 */
typedef struct OSThread {
    u64 opaque[0x318 / 8];
} OSThread;
#else
typedef struct OSThread {
    u64 opaque[16];
} OSThread;
#endif

BOOL OSCreateThread(OSThread* thread, void* (*func)(void*), void* param, void* stack, u32 stackSize,
                    OSPriority priority, u16 attr);
s32 OSResumeThread(OSThread* thread);
void OSCancelThread(OSThread* thread);
BOOL OSIsThreadTerminated(OSThread* thread);
OSThread* OSGetCurrentThread(void);

/* ---- relocatable modules ------------------------------------------------------------------
 * The game's menu modules (fze.*.rel) are compiled into the executable. These keep the
 * original entry points so the game's module manager code needs no special cases. */
typedef struct OSModuleInfo OSModuleInfo;
typedef struct OSModuleHeader OSModuleHeader;
BOOL OSLink(OSModuleInfo* newModule, void* bss);
BOOL OSLinkFixed(OSModuleInfo* newModule, void* bss);
BOOL OSUnlink(OSModuleInfo* oldModule);
void OSSetStringTable(const void* stringTable);

/* ---- system font (IPL ROM font; natively a built-in font) ---------------------------------- */

#define OS_FONT_ENCODE_ANSI 0u
#define OS_FONT_ENCODE_SJIS 1u
u16 OSGetFontEncode(void);
BOOL OSInitFont(void* fontData);
const char* OSGetFontTexture(const char* string, void** image, s32* x, s32* y, s32* width);
/* The console functions the game really calls at main.dol 0x8000CEBC / 0x8000D1F0 (the API
 * survey named them OSInitFont / OSGetFontTexture; the call sites pass the arguments below; caller:
 * the disc error screen, src/game/dol/main.c dvderr_init).
 * OSLoadFont: loads the system font into fontData (0x10120 bytes ANSI / 0x90EE4 bytes Shift-JIS)
 * using temp (0x3000 / 0x4D000 bytes) as work memory; returns the size of the font data, 0 on error.
 * OSGetFontTexel: draws the character at `string` (1 byte, or 2 for a Shift-JIS lead byte) into the
 * I4 texture `image` at x = pos texels (`stride`: the image row length in console units, 6 for the
 * game's 24x24 glyph images), stores its advance width in texels and returns the next character. */
u32 OSLoadFont(void* fontData, void* temp);
const char* OSGetFontTexel(const char* string, void* image, s32 pos, s32 stride, s32* width);

/* ---- save region (OSReboot) --------------------------------------------------------------- */

void OSSetSaveRegion(void* start, void* end);
/* The region set by OSSetSaveRegion before the last reset (both NULL if none); the game reads it at
 * start-up (main.dol 0x8000EE5C, named AXFXGetHooks in the API survey). */
void OSGetSaveRegion(void** start, void** end);

DOLPHIN_EXTERN_C_END

#endif
