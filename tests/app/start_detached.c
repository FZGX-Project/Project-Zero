/* Test helper (tests/cmake/v090_window.cmake): starts a program the way Explorer or a shortcut does - with no standard
   handles at all, nothing inherited, no console (DETACHED_PROCESS) - waits for it and returns its exit code. The
   program's environment is this helper's (set it with `cmake -E env NAME=VALUE start_detached ...`).
     start_detached [--desktop] [--timeout SECONDS] [--no-console | --hidden-console] <program> [arguments...]
   --desktop: the program runs on a desktop of its own that nobody sees (CreateDesktopW, in this helper's own window
   station): a window or a message box it might open by mistake cannot wait on the user's screen; for runs without
   graphics only (a graphics API on such a desktop is not something the tests rely on).
   --timeout: the program (with everything it started) is ended after SECONDS (default 60), and the helper returns 124
   with a message on its standard error. The program runs in a job object that ends it when the helper ends, so a
   helper ended by ctest's own time limit leaves nothing behind.
   --no-console: this helper leaves its own console first (FreeConsole), so the program cannot attach to one either
   (AttachConsole(ATTACH_PARENT_PROCESS) finds none), exactly as when Explorer starts it. Never for a program that may
   be given --console: it would open a text window of its own.
   --hidden-console: as a command prompt typed into: the program still gets no standard handles, but its parent (a
   second copy of this helper, started with CREATE_NO_WINDOW: a console of its own without a window, as the scripts'
   detached runner uses) has a console the program may attach to. After the program ended, the helper prints that
   console's text on its standard output, between the lines "start_detached: console text:" and "start_detached: end
   of console text" (what the program printed into a command prompt's window).
   Exit codes of its own: 64 bad arguments, 70 the desktop or job could not be made, 71 the program could not start. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>

/* Appends one argument to `cmd` quoted the way the C runtime's argument parser reads it back. */
static void append_quoted(wchar_t* cmd, size_t size, const wchar_t* arg) {
  size_t n = wcslen(cmd);
  if (n && n + 1 < size) cmd[n++] = L' ';
  if (n + 1 < size) cmd[n++] = L'"';
  for (const wchar_t* p = arg;; p++) {
    size_t slashes = 0;
    while (*p == L'\\') p++, slashes++;
    /* backslashes before a quote or the closing quote are doubled; a quote is escaped */
    const size_t copies = (*p == L'"' || *p == 0) ? slashes * 2 : slashes;
    for (size_t k = 0; k < copies && n + 1 < size; k++) cmd[n++] = L'\\';
    if (*p == 0) break;
    if (*p == L'"' && n + 1 < size) cmd[n++] = L'\\';
    if (n + 1 < size) cmd[n++] = *p;
  }
  if (n + 1 < size) cmd[n++] = L'"';
  cmd[n] = 0;
}

/* A job object that ends everything in it when its last handle closes (this helper's end). */
static HANDLE kill_on_close_job(void) {
  HANDLE job = CreateJobObjectW(NULL, NULL);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
  memset(&limits, 0, sizeof limits);
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (job && !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits)) {
    CloseHandle(job);
    job = NULL;
  }
  return job;
}

/* --hidden-console: this helper again, with "--console-host" first, in a console of its own that has no window
   (CREATE_NO_WINDOW); its standard output and error are this helper's. Returns its exit code. */
static int run_console_host(int argc, wchar_t** argv) {
  static wchar_t cmd[32768];
  wchar_t self[MAX_PATH];
  if (!GetModuleFileNameW(NULL, self, MAX_PATH)) return 71;
  cmd[0] = 0;
  append_quoted(cmd, sizeof cmd / sizeof cmd[0], self);
  append_quoted(cmd, sizeof cmd / sizeof cmd[0], L"--console-host");
  for (int k = 1; k < argc; k++)
    if (wcscmp(argv[k], L"--hidden-console") != 0) append_quoted(cmd, sizeof cmd / sizeof cmd[0], argv[k]);
  HANDLE job = kill_on_close_job();
  if (!job) {
    fprintf(stderr, "start_detached: cannot make a job object (error %lu)\n", GetLastError());
    return 70;
  }
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE), err = GetStdHandle(STD_ERROR_HANDLE);
  STARTUPINFOW si;
  memset(&si, 0, sizeof si);
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = NULL;
  si.hStdOutput = out;
  si.hStdError = err;
  if (out) SetHandleInformation(out, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
  if (err) SetHandleInformation(err, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
  fflush(stdout);
  fflush(stderr);
  PROCESS_INFORMATION pi;
  if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
    fprintf(stderr, "start_detached: cannot start the console host (error %lu)\n", GetLastError());
    return 71;
  }
  if (!AssignProcessToJobObject(job, pi.hProcess)) {
    fprintf(stderr, "start_detached: cannot put the console host into the job (error %lu)\n", GetLastError());
    TerminateProcess(pi.hProcess, 70);
    return 70;
  }
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(job);
  return (int)code;
}

/* --console-host: this helper's own console's text, row by row up to the cursor's row, on its standard output. */
static void print_console_text(void) {
  HANDLE con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
  CONSOLE_SCREEN_BUFFER_INFO info;
  printf("start_detached: console text:\n");
  if (con != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(con, &info)) {
    const SHORT width = info.dwSize.X;
    wchar_t* row = (wchar_t*)calloc((size_t)width + 1, sizeof(wchar_t));
    char* utf8 = (char*)calloc((size_t)width * 4 + 1, 1);
    for (SHORT y = 0; row && utf8 && y <= info.dwCursorPosition.Y; y++) {
      DWORD got = 0;
      COORD at = {0, y};
      if (!ReadConsoleOutputCharacterW(con, row, (DWORD)width, at, &got)) break;
      while (got > 0 && row[got - 1] == L' ') got--;
      const int n = WideCharToMultiByte(CP_UTF8, 0, row, (int)got, utf8, width * 4, NULL, NULL);
      utf8[n > 0 ? n : 0] = 0;
      printf("%s\n", utf8);
    }
    free(row);
    free(utf8);
  } else {
    printf("(no console to read: error %lu)\n", GetLastError());
  }
  printf("start_detached: end of console text\n");
  if (con != INVALID_HANDLE_VALUE) CloseHandle(con);
}

int main(void) {
  int argc = 0;
  wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return 64;
  int use_desktop = 0, hidden_console = 0, console_host = 0, no_console = 0;
  double timeout_s = 60.0;
  int i = 1;
  for (; i < argc; i++) {
    if (wcscmp(argv[i], L"--desktop") == 0) {
      use_desktop = 1;
    } else if (wcscmp(argv[i], L"--timeout") == 0 && i + 1 < argc) {
      timeout_s = _wtof(argv[++i]);
    } else if (wcscmp(argv[i], L"--no-console") == 0) {
      no_console = 1;
    } else if (wcscmp(argv[i], L"--hidden-console") == 0) {
      hidden_console = 1;
    } else if (wcscmp(argv[i], L"--console-host") == 0) {
      console_host = 1;
    } else {
      break;
    }
  }
  if (i >= argc || timeout_s <= 0.0 || (no_console && hidden_console)) {
    fprintf(stderr, "usage: start_detached [--desktop] [--timeout SECONDS] [--no-console | --hidden-console] "
                    "<program> [arguments...]\n");
    return 64;
  }
  if (hidden_console && !console_host) return run_console_host(argc, argv);
  if (console_host && GetConsoleWindow() != NULL) {  /* (CREATE_NO_WINDOW gives a console without a window) */
    fprintf(stderr, "start_detached: the console host's console has a window: the program is not started\n");
    return 70;
  }
  static wchar_t cmd[32768];
  cmd[0] = 0;
  for (int k = i; k < argc; k++) append_quoted(cmd, sizeof cmd / sizeof cmd[0], argv[k]);
  if (no_console) FreeConsole();  /* (this helper's standard handles - ctest's pipes - stay) */

  /* the job: everything the program starts ends with it, and with this helper */
  HANDLE job = kill_on_close_job();
  if (!job) {
    fprintf(stderr, "start_detached: cannot make a job object (error %lu)\n", GetLastError());
    return 70;
  }
  HDESK desk = NULL;
  wchar_t desk_path[384] = L"";
  if (use_desktop) {
    wchar_t name[64];
    swprintf(name, 64, L"fzgx-test-%lu-%llu", GetCurrentProcessId(), (unsigned long long)GetTickCount64());
    desk = CreateDesktopW(name, NULL, NULL, 0, GENERIC_ALL, NULL);
    if (!desk) {
      fprintf(stderr, "start_detached: cannot make a desktop (error %lu)\n", GetLastError());
      return 70;
    }
    /* the desktop is made in this helper's window station (WinSta0 for a logged-on user; another one for a service
       or a task that runs without a logon): the program is pointed at that station's desktop */
    wchar_t station[256] = L"";
    DWORD needed = 0;
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, station, sizeof station, &needed) ||
        !station[0]) {
      fprintf(stderr, "start_detached: cannot read the window station's name (error %lu)\n", GetLastError());
      CloseDesktop(desk);
      return 70;
    }
    swprintf(desk_path, 384, L"%ls\\%ls", station, name);
  }

  STARTUPINFOW si;
  memset(&si, 0, sizeof si);
  si.cb = sizeof si;
  if (use_desktop) si.lpDesktop = desk_path;
  PROCESS_INFORMATION pi;
  /* like a double-click: this helper's standard handles are taken away while the program starts, so it gets none
     (a window program then has no standard handles at all; a console program has no console: DETACHED_PROCESS; with
     --hidden-console a console program shares this helper's hidden console instead) */
  HANDLE keep[3] = {GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE)};
  SetStdHandle(STD_INPUT_HANDLE, NULL);
  SetStdHandle(STD_OUTPUT_HANDLE, NULL);
  SetStdHandle(STD_ERROR_HANDLE, NULL);
  const DWORD flags = (console_host ? 0 : DETACHED_PROCESS) | CREATE_SUSPENDED;
  const BOOL started = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, flags, NULL, NULL, &si, &pi);
  const DWORD start_error = GetLastError();
  SetStdHandle(STD_INPUT_HANDLE, keep[0]);
  SetStdHandle(STD_OUTPUT_HANDLE, keep[1]);
  SetStdHandle(STD_ERROR_HANDLE, keep[2]);
  if (!started) {
    fprintf(stderr, "start_detached: cannot start %ls (error %lu)\n", argv[i], start_error);
    if (desk) CloseDesktop(desk);
    return 71;
  }
  if (!AssignProcessToJobObject(job, pi.hProcess)) {
    fprintf(stderr, "start_detached: cannot put the program into the job (error %lu)\n", GetLastError());
    TerminateProcess(pi.hProcess, 70);
    return 70;
  }
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  const DWORD wait_ms = (DWORD)(timeout_s * 1000.0);
  if (WaitForSingleObject(pi.hProcess, wait_ms) != WAIT_OBJECT_0) {
    TerminateJobObject(job, 124);
    WaitForSingleObject(pi.hProcess, 5000);
    fprintf(stderr, "start_detached: the program did not end within %.0f s and was ended (a window or a message box "
                    "waiting for a click?)\n", timeout_s);
    if (desk) CloseDesktop(desk);
    return 124;
  }
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  /* what the program left running ends here (the job's limit), before the desktop goes */
  CloseHandle(job);
  if (desk) CloseDesktop(desk);
  if (console_host) print_console_text();
  printf("start_detached: exit code %lu\n", code);
  return (int)code;
}
