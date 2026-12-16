// The program's standard output and standard error (docs/DIAGNOSTICS.md "Session log"). On Windows
// ProjectZero.exe is a window program: started from Explorer or a shortcut it has no text window and no standard
// handles at all, so the C runtime's stdout and stderr have no descriptor and every printf would go nowhere - not even
// into the session log, which captures descriptors 1 and 2 (session_log.h). setup() repairs that before anything is
// printed:
// - a stream that has a destination (a pipe or a file: every tool, test and script, also a .bat file's redirection)
//   is never touched;
// - with --console (or --help) and a stream without one, the program attaches to the console of the program that
//   started it (a command prompt), or, with --console only, opens a text window of its own (started from Explorer or a
//   shortcut); Ctrl+C, Ctrl+Break and closing that console end the program as closing its window does (the game's own
//   quit, so the session log is closed and pending saves are written; closing the console waits up to about 4 s for
//   that);
// - any other stream without a destination writes into NUL, on its descriptor 1 or 2, so the session log keeps it.
// A wrong option typed in a command prompt (attach_for_message) prints into that prompt's console too.
// describe() tells the session log's header where the text went. Linux and macOS: the switch is accepted and nothing
// else changes (a program there always has its descriptors 1 and 2).
#pragma once

#include <string>

namespace fzgx::app::console {

// Call first in main, before anything is printed and before the options are read (it reads `argv` for the exact
// words --console, --help and -h itself).
void setup(int argc, char** argv);

// After the options could not be read (a wrong option or value): when both streams went into NUL (no standard handles:
// typed in a command prompt, which does not wait for a window program, or started from Explorer), the program attaches
// to the console of the program that started it, if it has one, and both streams write into it. True: the message can
// be printed again, now where it is seen. Never a text window of its own, never a message box: started from Explorer or
// a shortcut there is no console to attach to, and nothing is shown (exit code 2).
bool attach_for_message();

// "stdout <kind>, stderr <kind>": pipe, file, console, console (attached), console (new), device, unknown (a handle of
// another type) or none (written into NUL), and ", repair failed" when a stream could not get its descriptor back (the
// session log then keeps less).
std::string describe();

// The game can take a quit request from now on (`ready`: after SDL_Init with its events; false again before
// SDL_Quit). Closing the program's console and Ctrl+Break then push SDL_EVENT_QUIT, as closing the game's window does.
// A Ctrl+C reaches the game another way once SDL is up: SDL3.dll sets the C runtime's signal(SIGINT) handler, whose
// console handler runs before this one and gives SDL_EVENT_QUIT too (this handler sees Ctrl+C only before SDL_Init or
// without SDL's events). Before `ready` (and in headless runs, which have no SDL event queue) the system's default ends
// the process.
void set_quit_ready(bool ready);

}  // namespace fzgx::app::console
