/* Test helper (tests/cmake/v091_boxes.cmake): starts a program on a desktop of its own that nobody sees (as
   start_detached --desktop), and for every message box the program opens there prints what it is, what it says and
   how wide its buttons are, then answers it:
     box_probe [--timeout SECONDS] [--output FILE] [--press LABEL]... <program> [arguments...]
   For each box, in order, one line "box: <title>", one line "kind: task dialog" (Windows' TaskDialog, used by SDL when
   the program runs with Common Controls 6: src/app/ProjectZero.manifest) or "kind: other dialog", one line
   "text: <line>" per line of the box's text (read through Windows' accessibility interface, MSAA, as a screen reader
   reads it: the whole text, also where the box shortens a long path with "..."; a task dialog can list its buttons
   before its text elements and rebuild them once shown, so the text is read again every 50 ms until two reads in a
   row give the same lines, at least one, for at most 2 s), and one line per button:
   'button: "<text>" width W text T fits' (or "cut"): W = the button's width, T = the width of its text in the button's
   own font (GetTextExtentPoint32), both in pixels; "fits" = at least 8 pixels (at 96 DPI) to spare.
   The n-th --press answers the n-th box with the first button whose text starts with LABEL; a box without one is
   answered with Escape (its cancel button). --output: the program's standard output and standard error go into FILE
   (made new; else the program has no standard handles, as when Explorer starts it). The program runs in a job object
   that ends it when this helper ends; after SECONDS (default 60) it is ended and the helper returns 124. Otherwise the
   helper prints "box_probe: N boxes, exit code C" and returns the program's exit code. Exit codes of its own: 64 bad
   arguments (an option without its value, more than 32 --press, no program), 70 the desktop, the job or the output
   file could not be made, 71 the program could not start, 72 a box was still open 5 s after its answer (the program
   is ended; found again, the same box would be counted and answered again until the time-out). */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <oleacc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>

#define TDM_CLICK_BUTTON_ID (WM_USER + 102) /* TaskDialog: "click" the button with this id (IDCANCEL = Escape) */

static DWORD g_pid;
static HWND g_box;

/* MSAA (oleacc.dll) and COM, loaded only after this thread moved to the private desktop: Windows refuses to move a
   thread that has a window or a hook (error 170), and loading these libraries with the program (linked) or starting
   COM gives the thread one. */
typedef HRESULT(WINAPI* AccFromWindowFn)(HWND, DWORD, REFIID, void**);
typedef HRESULT(WINAPI* AccChildrenFn)(IAccessible*, LONG, LONG, VARIANT*, LONG*);
typedef void(WINAPI* FreeStringFn)(BSTR);
typedef HRESULT(WINAPI* CoInitializeFn)(LPVOID);
static AccFromWindowFn g_from_window;
static AccChildrenFn g_children;
static FreeStringFn g_free_string;

static void load_msaa(void) {
  HMODULE ole32 = LoadLibraryW(L"ole32.dll"), oleaut32 = LoadLibraryW(L"oleaut32.dll"),
          oleacc = LoadLibraryW(L"oleacc.dll");
  CoInitializeFn co_initialize = ole32 ? (CoInitializeFn)(void*)GetProcAddress(ole32, "CoInitialize") : NULL;
  g_free_string = oleaut32 ? (FreeStringFn)(void*)GetProcAddress(oleaut32, "SysFreeString") : NULL;
  g_from_window = oleacc ? (AccFromWindowFn)(void*)GetProcAddress(oleacc, "AccessibleObjectFromWindow") : NULL;
  g_children = oleacc ? (AccChildrenFn)(void*)GetProcAddress(oleacc, "AccessibleChildren") : NULL;
  if (co_initialize) co_initialize(NULL);
}

/* A message box of the program: a visible top-level dialog window (class #32770) of its process. */
static BOOL CALLBACK find_box(HWND hwnd, LPARAM unused) {
  (void)unused;
  DWORD pid = 0;
  wchar_t cls[16];
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != g_pid || !IsWindowVisible(hwnd) || !GetClassNameW(hwnd, cls, 16) || wcscmp(cls, L"#32770") != 0)
    return TRUE;
  g_box = hwnd;
  return FALSE;
}

typedef struct {
  HWND buttons[32];
  int count;
  int task_dialog; /* a DirectUIHWND child: Windows' TaskDialog */
} Box;

static void collect(HWND hwnd, Box* box) {
  wchar_t cls[32];
  for (HWND c = GetWindow(hwnd, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
    if (GetClassNameW(c, cls, 32)) {
      if (wcscmp(cls, L"DirectUIHWND") == 0) box->task_dialog = 1;
      if (wcscmp(cls, L"Button") == 0 && IsWindowVisible(c) && box->count < 32) box->buttons[box->count++] = c;
    }
    collect(c, box);
  }
}

/* The button's text without the '&' of keyboard accelerators ("&&" is one '&'). */
static void label_of(HWND button, wchar_t* out, int size) {
  wchar_t text[256];
  GetWindowTextW(button, text, 256);
  int o = 0;
  for (int i = 0; text[i] && o + 1 < size; i++) {
    if (text[i] == L'&' && text[i + 1] == L'&')
      out[o++] = L'&', i++;
    else if (text[i] != L'&')
      out[o++] = text[i];
  }
  out[o] = 0;
}

static void print_utf8(const char* before, const wchar_t* text, const char* after) {
  char utf8[1024];
  if (WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8, NULL, NULL) <= 0) utf8[0] = 0;
  printf("%s%s%s", before, utf8, after);
}

/* The "text: " lines of one read of a box (collected first, printed once the read is final). */
static char g_texts[65536];
static size_t g_texts_len;

static void add_text(const char* s) {
  size_t n = strlen(s);
  if (g_texts_len + n < sizeof g_texts) {
    memcpy(g_texts + g_texts_len, s, n);
    g_texts_len += n;
    g_texts[g_texts_len] = 0;
  }
}

/* One "text: " line per line of a text element's name. */
static void print_text_lines(const wchar_t* name) {
  char utf8[8192];
  char one[2] = {0, 0};
  if (WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof utf8, NULL, NULL) <= 0) return;
  add_text("text: ");
  for (const char* c = utf8; *c; c++) {
    if (*c == '\n') {
      add_text("\ntext: ");
    } else if (*c != '\r') {
      one[0] = *c;
      add_text(one);
    }
  }
  add_text("\n");
}

static int is_text(IAccessible* acc, VARIANT child) {
  VARIANT role;
  memset(&role, 0, sizeof role);
  return SUCCEEDED(IAccessible_get_accRole(acc, child, &role)) && role.vt == VT_I4 &&
         role.lVal == ROLE_SYSTEM_STATICTEXT;
}

/* The names of the static text elements under `acc`, in the order MSAA lists them. */
static void print_texts_of(IAccessible* acc, int depth) {
  VARIANT self;
  memset(&self, 0, sizeof self);
  self.vt = VT_I4;
  self.lVal = CHILDID_SELF;
  BSTR name = NULL;
  if (is_text(acc, self) && SUCCEEDED(IAccessible_get_accName(acc, self, &name)) && name) {
    print_text_lines(name);
    g_free_string(name);
  }
  long count = 0;
  if (depth > 16 || FAILED(IAccessible_get_accChildCount(acc, &count)) || count <= 0) return;
  VARIANT* kids = (VARIANT*)calloc((size_t)count, sizeof(VARIANT));
  long got = 0;
  if (kids && SUCCEEDED(g_children(acc, 0, count, kids, &got))) {
    for (long i = 0; i < got; i++) {
      if (kids[i].vt == VT_DISPATCH && kids[i].pdispVal) {
        IAccessible* child = NULL;
        if (SUCCEEDED(IDispatch_QueryInterface(kids[i].pdispVal, &IID_IAccessible, (void**)&child)) && child) {
          print_texts_of(child, depth + 1);
          IAccessible_Release(child);
        }
        IDispatch_Release(kids[i].pdispVal);
      } else if (kids[i].vt == VT_I4 && is_text(acc, kids[i])) {
        BSTR n = NULL;
        if (SUCCEEDED(IAccessible_get_accName(acc, kids[i], &n)) && n) {
          print_text_lines(n);
          g_free_string(n);
        }
      }
    }
  }
  free(kids);
}

/* One read of the box's text into g_texts; 0 when the box gives no accessible object. */
static int read_texts(HWND hwnd) {
  IAccessible* acc = NULL;
  g_texts_len = 0;
  g_texts[0] = 0;
  if (FAILED(g_from_window(hwnd, (DWORD)OBJID_CLIENT, &IID_IAccessible, (void**)&acc)) || !acc) return 0;
  print_texts_of(acc, 0);
  IAccessible_Release(acc);
  return 1;
}

static void print_texts(HWND hwnd) {
  static char last[sizeof g_texts];
  if (!g_from_window || !g_children || !g_free_string || !read_texts(hwnd)) {
    printf("text: (not readable)\n");
    return;
  }
  /* the text elements can come into the tree after the buttons and be rebuilt once shown: read again every 50 ms
     until two reads in a row give the same lines, at least one (at most 2 s); then print the last read */
  for (int k = 0; k < 40 && IsWindow(hwnd); k++) {
    memcpy(last, g_texts, g_texts_len + 1);
    Sleep(50);
    if (!read_texts(hwnd)) {
      /* gone meanwhile: keep the read before */
      g_texts_len = strlen(last);
      memcpy(g_texts, last, g_texts_len + 1);
      break;
    }
    if (g_texts_len > 0 && strcmp(last, g_texts) == 0) break;
  }
  fputs(g_texts, stdout);
}

/* Prints the box and answers it with `press` (UTF-8 label start, or NULL: Escape). */
static void probe(HWND hwnd, const char* press) {
  wchar_t title[256], label[256], want[256] = L"";
  GetWindowTextW(hwnd, title, 256);
  print_utf8("box: ", title, "\n");
  Box box;
  memset(&box, 0, sizeof box);
  collect(hwnd, &box);
  printf("kind: %s\n", box.task_dialog ? "task dialog" : "other dialog");
  print_texts(hwnd);
  const UINT dpi = GetDpiForWindow(hwnd) ? GetDpiForWindow(hwnd) : 96;
  if (press) MultiByteToWideChar(CP_UTF8, 0, press, -1, want, 256);
  HWND chosen = NULL;
  for (int i = 0; i < box.count; i++) {
    label_of(box.buttons[i], label, 256);
    /* the button's font is the program's GDI object: this helper makes the same font (its LOGFONT) for itself */
    LOGFONTW lf;
    memset(&lf, 0, sizeof lf);
    HFONT theirs = (HFONT)SendMessageW(box.buttons[i], WM_GETFONT, 0, 0);
    HFONT mine = theirs && GetObjectW(theirs, sizeof lf, &lf) ? CreateFontIndirectW(&lf) : NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ old = mine ? SelectObject(dc, mine) : NULL;
    SIZE text = {0, 0};
    GetTextExtentPoint32W(dc, label, (int)wcslen(label), &text);
    if (old) SelectObject(dc, old);
    if (mine) DeleteObject(mine);
    DeleteDC(dc);
    if (!mine) text.cx = 100000; /* no font to measure with: counted as cut */
    RECT r;
    GetClientRect(box.buttons[i], &r);
    const long width = r.right - r.left;
    print_utf8("button: \"", label, "\"");
    printf(" width %ld text %ld %s\n", width, text.cx, width - text.cx >= (long)(8 * dpi / 96) ? "fits" : "cut");
    if (press && !chosen && wcsncmp(label, want, wcslen(want)) == 0) chosen = box.buttons[i];
  }
  fflush(stdout);
  if (chosen) {
    /* a click: BM_CLICK on the button (a task dialog's buttons are real buttons without dialog ids) */
    PostMessageW(chosen, BM_CLICK, 0, 0);
  } else if (box.task_dialog) {
    PostMessageW(hwnd, TDM_CLICK_BUTTON_ID, IDCANCEL, 0);
  } else {
    PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
  }
}

static int usage(void) {
  fprintf(stderr, "usage: box_probe [--timeout SECONDS] [--output FILE] [--press LABEL]... <program> [arguments...]\n"
                  "(at most 32 --press)\n");
  return 64;
}

int main(void) {
  int argc = 0;
  wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return 64;
  double timeout_s = 60.0;
  const wchar_t* output = NULL;
  char* presses[32];
  int press_count = 0, i = 1;
  for (; i < argc; i++) {
    const int is_timeout = wcscmp(argv[i], L"--timeout") == 0, is_output = wcscmp(argv[i], L"--output") == 0,
              is_press = wcscmp(argv[i], L"--press") == 0;
    if (!is_timeout && !is_output && !is_press) break; /* the program */
    /* an option without its value, or a 33rd --press: never taken for the program's name */
    if (i + 1 >= argc || (is_press && press_count == 32)) return usage();
    if (is_timeout) {
      timeout_s = _wtof(argv[++i]);
    } else if (is_output) {
      output = argv[++i];
    } else {
      presses[press_count] = (char*)malloc(1024);
      if (WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, presses[press_count], 1024, NULL, NULL) <= 0) return 64;
      press_count++;
    }
  }
  if (i >= argc || timeout_s <= 0.0) return usage();
  static wchar_t cmd[32768];
  cmd[0] = 0;
  for (int k = i; k < argc; k++) {
    /* quoted for the C runtime's argument parser (no argument of the tests ends in a backslash or holds a quote) */
    wcscat(cmd, k == i ? L"\"" : L" \"");
    wcscat(cmd, argv[k]);
    wcscat(cmd, L"\"");
  }
  HANDLE job = CreateJobObjectW(NULL, NULL);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
  memset(&limits, 0, sizeof limits);
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits)) {
    fprintf(stderr, "box_probe: cannot make a job object (error %lu)\n", GetLastError());
    return 70;
  }
  wchar_t name[64], station[256] = L"", desk_path[384];
  swprintf(name, 64, L"fzgx-box-%lu-%llu", GetCurrentProcessId(), (unsigned long long)GetTickCount64());
  HDESK desk = CreateDesktopW(name, NULL, NULL, 0, GENERIC_ALL, NULL);
  DWORD needed = 0;
  if (!desk || !GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, station, sizeof station, &needed)) {
    fprintf(stderr, "box_probe: cannot make a desktop (error %lu)\n", GetLastError());
    return 70;
  }
  swprintf(desk_path, 384, L"%ls\\%ls", station, name);
  /* this thread looks at the boxes and measures their buttons on that desktop (it has no windows of its own) */
  if (!SetThreadDesktop(desk)) {
    fprintf(stderr, "box_probe: cannot use the desktop (error %lu)\n", GetLastError());
    return 70;
  }
  load_msaa();
  STARTUPINFOEXW si;
  memset(&si, 0, sizeof si);
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.lpDesktop = desk_path;
  /* --output: the file is the only handle the program inherits (not this helper's own pipes from ctest) */
  HANDLE out_file = INVALID_HANDLE_VALUE;
  LPPROC_THREAD_ATTRIBUTE_LIST attributes = NULL;
  if (output) {
    SECURITY_ATTRIBUTES inherit = {sizeof inherit, NULL, TRUE};
    out_file = CreateFileW(output, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    SIZE_T attributes_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attributes_size);
    attributes = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(attributes_size);
    if (out_file == INVALID_HANDLE_VALUE || !attributes ||
        !InitializeProcThreadAttributeList(attributes, 1, 0, &attributes_size) ||
        !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &out_file, sizeof out_file, NULL,
                                   NULL)) {
      fprintf(stderr, "box_probe: cannot make the output file %ls (error %lu)\n", output, GetLastError());
      return 70;
    }
    si.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = out_file;
    si.lpAttributeList = attributes;
  }
  PROCESS_INFORMATION pi;
  if (!CreateProcessW(NULL, cmd, NULL, NULL, output ? TRUE : FALSE,
                      CREATE_SUSPENDED | CREATE_NO_WINDOW | (output ? EXTENDED_STARTUPINFO_PRESENT : 0), NULL, NULL,
                      &si.StartupInfo, &pi)) {
    fprintf(stderr, "box_probe: cannot start %ls (error %lu)\n", argv[i], GetLastError());
    return 71;
  }
  if (attributes) DeleteProcThreadAttributeList(attributes);
  if (out_file != INVALID_HANDLE_VALUE) CloseHandle(out_file); /* the program has its own copy */
  if (!AssignProcessToJobObject(job, pi.hProcess)) {
    fprintf(stderr, "box_probe: cannot put the program into the job (error %lu)\n", GetLastError());
    TerminateProcess(pi.hProcess, 70);
    return 70;
  }
  g_pid = pi.dwProcessId;
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  const ULONGLONG end = GetTickCount64() + (ULONGLONG)(timeout_s * 1000.0);
  int boxes = 0;
  while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT) {
    if (GetTickCount64() > end) {
      TerminateJobObject(job, 124);
      WaitForSingleObject(pi.hProcess, 5000);
      fprintf(stderr, "box_probe: the program did not end within %.0f s and was ended\n", timeout_s);
      return 124;
    }
    g_box = NULL;
    EnumDesktopWindows(desk, find_box, 0);
    if (!g_box) continue;
    Sleep(300); /* laid out and drawn */
    if (!IsWindow(g_box)) continue;
    probe(g_box, boxes < press_count ? presses[boxes] : NULL);
    boxes++;
    for (int k = 0; k < 100 && IsWindow(g_box); k++) Sleep(50); /* answered: gone */
    if (IsWindow(g_box) && IsWindowVisible(g_box)) {
      /* still open: the program did not take the answer (found again, it would count as a new box) */
      TerminateJobObject(job, 72);
      WaitForSingleObject(pi.hProcess, 5000);
      fprintf(stderr, "box_probe: the box stayed open after the answer (%d boxes); the program was ended\n", boxes);
      return 72;
    }
  }
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(job);
  CloseDesktop(desk);
  printf("box_probe: %d boxes, exit code %lu\n", boxes, code);
  return (int)code;
}
