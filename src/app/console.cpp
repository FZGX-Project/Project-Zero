// The program's standard output and standard error; see console.h and docs/DIAGNOSTICS.md.
#include "console.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fzgx::app::console {

namespace {

std::string g_kind[2] = {"none", "none"};  // where stdout and stderr write (describe)
bool g_repair_failed = false;
#ifdef _WIN32
bool g_nul[2] = {false, false};  // setup gave the stream a descriptor writing into NUL (attach_for_message)
#endif
std::atomic<bool> g_quit_ready{false};

#ifdef _WIN32
HANDLE g_exit_done = nullptr;  // set by the program's last exit step: closing the console waits for it

// Where descriptor `fd` (it has one) writes.
std::string kind_of(int fd) {
  const HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
  if (h == INVALID_HANDLE_VALUE || h == nullptr) return "none";
  switch (GetFileType(h)) {
    case FILE_TYPE_PIPE:
      return "pipe";
    case FILE_TYPE_DISK:
      return "file";
    case FILE_TYPE_CHAR: {
      DWORD mode = 0;
      return GetConsoleMode(h, &mode) ? "console" : "device";  // (NUL and other character devices: "device")
    }
    default:
      return "unknown";
  }
}

// Gives `f`, a stream without a descriptor, the descriptor `fd` (1 or 2) writing into `path` (CONOUT$ or NUL). The C
// runtime marks descriptors 0-2 of a program started without standard handles as open with no handle behind them:
// closing `fd` first makes it the lowest free one, which freopen takes. False if the stream did not get `fd`.
bool reopen(std::FILE* f, int fd, const char* path) {
  _close(fd);
  if (!std::freopen(path, "w", f)) return false;
  return _fileno(f) == fd;
}

// Closing the console (the program's own, or the command prompt's it attached to) and Ctrl+Break: the game's own quit,
// as closing its window, instead of the system's default (which ends the process at once, before the session log is
// closed and pending saves are written). Runs on a thread the system starts for it.
// Ctrl+C normally never gets here while SDL is up: SDL3.dll installs a SIGINT handler with the C runtime's signal(),
// which registers that runtime's own console handler after this one, so it runs first; it calls SDL's handler (which
// queues SDL_EVENT_QUIT: the same quit) and returns TRUE. This handler sees Ctrl+C only before SDL_Init or without
// SDL's events, where it returns FALSE (the system's default).
// Never install a SIGBREAK handler with signal(): the C runtime maps closing the console (and Ctrl+Break) to SIGBREAK
// in its console handler, which would then run ahead of this one, and the console's close would end the program
// without the wait for its normal exit below.
BOOL WINAPI on_console_event(DWORD type) {
  if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT && type != CTRL_CLOSE_EVENT) return FALSE;
  if (!g_quit_ready.load()) return FALSE;  // no SDL event queue (yet, or any more, or headless): the system's default
  const char* what = type == CTRL_C_EVENT       ? "Ctrl+C"
                     : type == CTRL_BREAK_EVENT ? "Ctrl+Break"
                                                : "the console was closed";
  // said before the quit is queued: the game can reach its end (and the session log its last line) right after it
  std::printf("console: %s: the game is asked to quit (as when its window is closed)\n", what);
  std::fflush(stdout);
  SDL_Event e;
  SDL_zero(e);
  e.type = SDL_EVENT_QUIT;
  if (!SDL_PushEvent(&e)) {
    std::printf("console: %s: the game could not be asked to quit: Windows ends the program\n", what);
    std::fflush(stdout);
    return FALSE;
  }
  // the system ends the process as soon as this returns for a closed console: wait for the program's own exit (its
  // last exit step sets g_exit_done), at most about 4 s (the system itself waits about 5)
  if (type == CTRL_CLOSE_EVENT && g_exit_done) WaitForSingleObject(g_exit_done, 4000);
  return TRUE;
}
#endif

}  // namespace

void setup(int argc, char** argv) {
  bool want_console = false, want_help = false;
  for (int i = 1; i < argc; i++) {
    if (std::strcmp(argv[i], "--console") == 0)
      want_console = true;
    else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0)
      want_help = true;
  }
#ifdef _WIN32
  std::FILE* const streams[2] = {stdout, stderr};
  bool missing[2];
  // which streams have no descriptor, decided before any console call (attaching to a console gives the process its
  // handles, not the C runtime's streams their descriptors)
  for (int k = 0; k < 2; k++) {
    missing[k] = _fileno(streams[k]) < 0;
    if (!missing[k]) g_kind[k] = kind_of(_fileno(streams[k]));
  }
  if (!missing[0] && !missing[1]) return;  // pipes or files (every tool and test), or a console: never touched
  std::string console;  // the console the missing streams write into ("" = none: NUL)
  if (want_console || want_help) {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {  // the command prompt's that started the program
      console = "console (attached)";
    } else if (want_console && AllocConsole()) {  // started from Explorer or a shortcut: a text window of its own
      console = "console (new)";
      SetConsoleOutputCP(CP_UTF8);  // (paths and names print as they are; an attached prompt's code page stays)
      // no QuickEdit: text selected in the window with the mouse would stop every write to it, and with it the game
      const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
      DWORD mode = 0;
      if (in != INVALID_HANDLE_VALUE && in != nullptr && GetConsoleMode(in, &mode))
        SetConsoleMode(in, (mode | ENABLE_EXTENDED_FLAGS) & ~static_cast<DWORD>(ENABLE_QUICK_EDIT_MODE));
    }
  }
  for (int k = 0; k < 2; k++) {  // stdout first (descriptor 1), then stderr (2)
    if (!missing[k]) continue;
    if (!reopen(streams[k], k + 1, console.empty() ? "NUL" : "CONOUT$")) g_repair_failed = true;
    g_kind[k] = console.empty() ? "none" : console;
    g_nul[k] = console.empty();
  }
  if (!console.empty()) {
    g_exit_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::atexit([] {  // (registered first in main: runs after every other exit step)
      if (g_exit_done) SetEvent(g_exit_done);
    });
    SetConsoleCtrlHandler(on_console_event, TRUE);
  }
#else
  (void)want_console, (void)want_help;
  for (int k = 0; k < 2; k++) {
    struct stat st;
    if (fstat(k + 1, &st) != 0)
      g_kind[k] = "none";
    else if (S_ISFIFO(st.st_mode))
      g_kind[k] = "pipe";
    else if (S_ISREG(st.st_mode))
      g_kind[k] = "file";
    else if (isatty(k + 1))
      g_kind[k] = "console";
    else
      g_kind[k] = "device";
  }
#endif
}

bool attach_for_message() {
#ifdef _WIN32
  if (!g_nul[0] || !g_nul[1]) return false;  // the text went somewhere already (a pipe, a file, a console)
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) return false;  // no console to print into: nothing (never a new window)
  std::FILE* const streams[2] = {stdout, stderr};
  for (int k = 0; k < 2; k++) {
    std::fflush(streams[k]);
    if (!reopen(streams[k], k + 1, "CONOUT$")) g_repair_failed = true;
    g_kind[k] = "console (attached)";
    g_nul[k] = false;
  }
  return true;
#else
  return false;
#endif
}

std::string describe() {
  return "stdout " + g_kind[0] + ", stderr " + g_kind[1] + (g_repair_failed ? ", repair failed" : "");
}

void set_quit_ready(bool ready) { g_quit_ready.store(ready); }

}  // namespace fzgx::app::console
