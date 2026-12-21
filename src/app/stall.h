// The stall catcher (docs/DIAGNOSTICS.md "Stalls"): when the game is late with a picture in a real-time session, it
// finds out where the game thread is and what it waits for, and writes a line to the session log for every stall:
//
//   stall: 312 ms without a game picture (after frame 4567, scene MD_GAME / SMD_GAME_TOP, race state SMD_GAME_RACE, in
//   a race): the game thread is in vk fence wait (the GPU still draws an older frame) for 290 ms; its CPU time 4 ms of
//   312 (it waits) | stack: ntdll!NtWaitForSingleObject+0x14 <- ... <- render::vk::VulkanBackend::begin_frame+0x5a <-
//   ... | page faults +12 | system CPU 63 % | other programs: clang++ (6) 45 %, example.exe 6 % | the next picture came
//   after 354 ms
//
// A stall is 150 ms without a game picture (FZGX_STALL_MS=150,300: the first and the second look; 0 = off). Three
// kinds, each with its own limits: the game's own loading pauses (it was idle - waiting for the display's retrace
// without drawing, as in its loading loops - most of the time since its last picture, the retraces it waited for kept
// coming, and no race was in its racing state: the game's own state read at the look, or at the next picture - a
// state change's loading loop, the race result's or a new mode's, runs before the next picture) get one compact line
// each when they end, with the program's page faults and the system's CPU load; stalls in a race (the race itself:
// diag_game.h's racing state of a race the players drive; the title's attract race and replays count as elsewhere)
// and elsewhere get a full look at most 4 times a minute each and at least every 5 s during a long slowdown, and a
// short line otherwise. The second look checks the kind again: a loading pause whose retraces stopped gets a full or
// short line instead (it says so), and a look that only the racing state kept from being a loading pause becomes a
// loading line when the race left that state and the retraces kept coming. These later checks leave the time of the
// game's own disc reads out (no retrace runs while the game thread reads a file: a slow disc read is part of the
// loading, not a freeze); a loading pause over the 20 lines a minute gets no line but the same second check. A stall
// that was over before the catcher looked (between two of its polls, or its own thread did not run meanwhile) gets a
// line at the next picture: a loading line by the same rule (the racing state at that picture), else a short one. Every
// line says when the catcher's own thread did not run for 100 ms or more of the stall (it got no processor: the whole
// program or the PC stood still, or other work kept every processor busy), and a stall in which the game was idle most
// of the time but is no loading pause says why (the retraces stopped, or a race ran). A full look (two per stall: at
// 150 and 300 ms) samples the game thread's stack (suspended for some microseconds: the registers and a copy of its
// stack, nothing else; the stack is walked and named after it runs again), reads its stall markers
// (src/render/stall_marker.h: "in <a call that can block> since <when>"), and measures what the PC did meanwhile: the
// game thread's CPU time (precise: under half of the time it waits, else it computes), the program's page faults, the
// system's CPU load and the other programs that used the most CPU (by name, unless the player turned that off:
// set_name_other_programs). When the game thread waits for the game's baton, the thread that holds it is named and
// sampled too. A short line has the marker, the CPU time, the page faults and the system's CPU load (nothing suspended,
// no process list). The watchdog thread of crash.cpp drives it (poll() every 25 ms).
//
// It never changes what the game sees: it only reads. It runs in real-time sessions with a window (players' runs,
// scripted real-time tests); not in --virtual-time or --headless runs unless FZGX_STALL_FORCE=1. Windows only for
// now: on other systems start() says so and the catcher stays off (the markers still compile and cost nothing).
// No look and no line: in the in-game menu, a native message box or the window's modal loop (the player drags or
// resizes it), a crash or hang report, and from the moment the program ends (stop()). A line says "not examined"
// under a debugger and while a problem report reads the picture; stalls while the window is minimized or a problem
// report is written in the background are examined and say so. A deliberate wait that begins after a stall's first
// look (crash.h deliberate_wait_ns: the player opens the in-game menu during a loading pause, the window goes behind
// another with Pause, a message box) is not the game's time: a loading line leaves it out of its length, its idle
// share, the retraces due and the CPU time and ends with "| and N ms of a deliberate wait left out (...)"; a full or
// short line says it with the time until the next picture ("after N ms (M ms of them a deliberate wait: ...)").
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace fzgx::app::stall {

// diag::start: whether the catcher runs (`real_time_window`: a real-time run with a window; FZGX_STALL_FORCE=1 forces
// it), its limits (FZGX_STALL_MS) and the development switch FZGX_TEST_STALL (below). Prints one line saying so.
void start(bool real_time_window);
bool active();

// diag::frame, after every present, on the thread that presented (the game thread): the picture's time, that thread,
// its CPU cycles, the scheduler's idle time, the display's retrace count, the program's page faults (two system calls,
// under 1 us) and the renderer's pipeline counters; at a thread's first picture it opens and keeps its own handle (the
// main thread's is kept from start: neither needs open_thread's check against the system's clock). Also runs the
// development switch FZGX_TEST_STALL=<ms>@<frame>[-<to>][:<marker>][;...]
// (entries separated by ';', or by a comma followed by the next entry's "<ms>@": a marker name may contain commas): at
// presented frame <frame> the game thread stops for <ms> milliseconds, inside a stall marker named <marker> when given
// (it sleeps), else busy in the function fzgx_test_stall_busy (it computes); <ms>@<from>-<to> stops it at every
// presented frame from <from> to <to> (one "stall test:" line for the range; a game slower than the console for a
// while: diag.cpp's "frame rate:" line), and the entries that arm something for later (below) arm it at <from>. Entries
// with <ms> 0 or less are left out (give 1 where <ms> is unused). Some marker names are special: "baton" - a
// game context of the highest priority takes the game's baton and keeps it for <ms> (the game thread waits for it:
// stall_marker.h test_hold_baton); "minimized" - asleep in the marker "test stall while minimized" while the catcher
// is told the window is minimized (a hidden test window cannot be minimized); "idle" - the game thread's next wait for
// the display stands still for <ms> with the scheduler and the retraces held back, the time counted as idle
// (stall_marker.h test_freeze_idle: the whole program or the PC standing still while the game waits for the display);
// "idle-all" - the same, and the catcher's own thread does not run for as long either (its next poll waits <ms>
// first); "clock-back" - nothing stops (<ms> unused): from then on the catcher reads the system's clock a day early, as
// after the clock was set back (open_thread's check then refuses older threads, but not the game and main threads,
// whose handles are kept); "end-hang" - nothing stops now, but at the end of the program the watchdog thread stays
// <ms> in its last flush after writing the lines (as if stuck on its way out: crash.cpp's end then leaves it after
// about 1 s); "suspend-in-loading" - nothing stops now, but at the catcher's first look at the next loading pause a
// helper thread suspends the game thread for <ms>, outside a disc read (a loading pause that turns into a freeze of the
// whole program: the second look finds that the retraces stopped); "slow-read-in-loading" - the same, but the helper
// thread holds the game's next disc read in that pause still for <ms> (a slow disc: the pause stays a loading pause,
// and its line says how long the disc reads took); "menu-in-loading" - nothing stops (<ms> unused), but at the
// catcher's first look at the next loading pause it asks the in-game menu to open (the function of
// set_test_menu_opener: the menu opens at the game's next event pump, as when the player presses its key during the
// pause; the loading line then leaves the menu's time out). Tests only.
void presented(long frame);
// main.cpp, right after diag::start: the function that asks the in-game menu to open (ui::game_menu_request_open; it
// is called from the watchdog thread), for FZGX_TEST_STALL's ":menu-in-loading". Without it that entry only says so.
void set_test_menu_opener(void (*open_menu)());

// The player's privacy setting ([diagnostics] name_other_programs, settings.h; off by default since 1.0.1): the stall lines name
// the 5 other programs that used the most CPU, and other programs' modules on the stacks by name; off: only the whole
// system's CPU use, and those modules as "(another program's module)+offset" (our_module_path), also in the stall
// lines that state.txt lists from before. It applies from then on: lines already in the session log keep their names
// (reports copy the log as it is), and crash and hang reports always list the program's modules (needed to find a
// crash). Any thread, at any time.
void set_name_other_programs(bool on);

// The program ends (the window closed, Quit or Restart now in the in-game menu, or std::exit): no more looks and lines
// (the end's own waits are not stalls); the lines of looks already taken are written first (by the watchdog thread,
// waited for at most 100 ms, else at its last_poll; their stacks as module+offset only when no stack was named before
// in this session: stacks_named_yet). Also called by an end-of-program handler of the catcher. Any thread; idempotent.
void stop();
// The watchdog thread, once after its loop at the end of the program: the lines of looks already taken that stop()
// did not wait for (the watchdog was busy in a look then); nothing when they were written.
void last_poll();
// crash.cpp's end, when it leaves the watchdog thread running (it did not end within about 1 s): from now on the
// catcher writes nothing (the end goes on: it closes the session log; the catcher's objects are never destroyed, so a
// thread still inside a look or a line does not touch freed memory). Any thread.
void abandon();

// The watchdog thread (crash.cpp), every 25 ms: one atomic load and a clock read while pictures come (and three
// counters at each new picture: the start of a possible stall; the game's disc read in progress, from the markers, at a
// poll without a new picture); the looks, the measurements and the lines when one is late.
void poll();

// The last 5 stall lines of the session and the count of the game's loading pauses (state.txt of problem, crash and
// hang reports).
std::string recent_text();

// What capture_stack measured: how long the thread stood still, how much of its stack was copied, and whether the copy
// stopped below the stack's top at a page that was not in memory (paged out under memory pressure: copying it would
// have kept the thread suspended for a disk read; the frames above it are not in the walk).
struct CaptureInfo {
  double suspended_us = 0;
  size_t stack_bytes = 0;
  bool cut_at_paged_out = false;
};

// The return addresses of a thread of this process (Windows x64; elsewhere 0): the thread is suspended only while its
// registers and its stack are copied into a fixed buffer (no allocation, no lock, no logging, no symbol lookup then:
// it may hold the heap's, the loader's or the log's lock; its memory is read with ReadProcessMemory, which fails
// cleanly when the thread ended meanwhile), then the copy is walked with the unwind tables by the catcher's own
// interpreter of the unwind codes, every read inside the copy (a damaged or misread frame ends the walk, never the
// program). `thread_handle`: a HANDLE with THREAD_SUSPEND_RESUME, THREAD_GET_CONTEXT and THREAD_QUERY_INFORMATION
// access (open_thread). `info` (optional): CaptureInfo. Not for the calling thread itself. A thread that ends before
// or during the capture gives 0 frames.
size_t capture_stack(void* thread_handle, uint64_t* out, size_t max, CaptureInfo* info = nullptr);

// A handle of the thread of this program with this id (for capture_stack and thread_cycles), or nullptr: no such
// thread, a thread of another program (ids are shared by all programs), or a thread created after `seen` (a system
// time: system_time_now; 0: no such check) - the id was read at `seen` for a thread that has ended since, and a new
// thread got it. Close it with close_thread. An open handle keeps its thread's id from being reused. (The check
// compares the system's clock: a clock set back makes it refuse older threads until the clock catches up. The catcher
// needs it only for short-lived threads, the baton's holders; the game and main threads' handles are kept open.)
void* open_thread(uint64_t id, uint64_t seen);
void close_thread(void* thread_handle);
// The system's precise time now (100 ns units since 1601, as thread creation times; Windows; elsewhere 0).
uint64_t system_time_now();

// The CPU time of a thread, precisely (QueryThreadCycleTime: the processor cycles the thread ran, not the clock ticks
// of about 16 ms that GetThreadTimes counts in): thread_cycles reads the count (`thread_handle` nullptr: the calling
// thread), cycles_to_ms converts a difference of two counts into milliseconds with the rate of the processor's time
// stamp counter measured since start_cpu_clock (-1 before it ran, or less than 1 ms after it; the counter and the
// steady clock are read as a pair no preemption came between, else read again). Any thread.
void start_cpu_clock();
bool thread_cycles(void* thread_handle, uint64_t* cycles);
double cycles_to_ms(uint64_t cycles);

// One stack frame as the stall line shows it: "VulkanBackend::begin_frame+0x5a" (the program's own functions, without
// parameters), "ntdll!NtWaitForSingleObject+0x14" (other modules' exports), "gfxdrv64+0x12a40" (no name, or the
// nearest export 64 KB or more away). `first`: the frame is the instruction pointer itself, not a return address.
// `name_other_programs` false (the player's privacy setting off): a frame in another program's module (not
// our_module_path: an overlay's hook such as a screen recorder's, a Vulkan layer or an antivirus hook loaded
// into ours) is "(another program's module)+0x1a2b" (kOtherProgramsModule; the offset in that module).
std::string frame_text(uint64_t address, bool first, bool name_other_programs = true);
// A captured stack as the stall line shows it, innermost first: "ntdll!NtWaitForSingleObject+0x14 <- gfxdrv64 (5
// frames) <- render::vk::VulkanBackend::begin_frame+0x5a <- ..." (runs of unnamed frames of one module collapsed, a
// single one shown as module+offset; up to `max_program_frames` frames of the program itself; other programs' modules
// as frame_text says). Capture and naming: stall_stack.cpp (the watchdog thread; not thread-safe).
std::string stack_text(const uint64_t* frames, size_t n, int max_program_frames, bool name_other_programs = true);
// Whether stack_text or frame_text ran in this session (the symbol tables were used). The program's ending lines name
// stacks only then: a first use of the naming code while the program ends must not be able to hang its end (a
// first-time static registers an end handler, which waits for the C runtime's exit lock: stall.cpp, crash.cpp).
bool stacks_named_yet();
// A captured stack without names: "ntdll+0x9d4c4 <- ProjectZero+0x1a2b3 <- ..." (innermost first, up to 16 frames;
// each module+offset from the system's loader, the offsets of return addresses the call's as in stack_text; other
// programs' modules as stack_text says). No symbol table and nothing kept between calls.
std::string stack_text_plain(const uint64_t* frames, size_t n, bool name_other_programs = true);

// Whether a module (its full path) is ours, so that its name may appear in the stall lines with the privacy setting
// off: a module in the program's own folder (the program, SDL3.dll; not a folder below it) or anywhere in the Windows
// folder (the system's modules - ntdll, kernel32, KERNELBASE, user32, win32u, gdi32 ... - and the graphics driver's,
// which Windows keeps in System32\DriverStore). Any other module belongs to another program. Case and slashes do not
// matter. (Some other programs install their hook modules into the Windows folder too - a capture or sound overlay's
// DLL in System32: those count as the system's and keep their names.)
bool our_module_path(const std::string& path, const std::string& program_folder, const std::string& windows_folder);
inline constexpr char kOtherProgramsModule[] = "(another program's module)";

}  // namespace fzgx::app::stall

// The busy loop of FZGX_TEST_STALL without a marker (named, so the stall line's stack shows it).
extern "C" void fzgx_test_stall_busy(int milliseconds);
