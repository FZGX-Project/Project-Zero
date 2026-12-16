/* Test helper of box_probe_selftest (tests/cmake/v091_boxes.cmake): opens one dialog window of the kind a message box
   is (class #32770) with an OK button, and ignores every answer: a click on OK, Escape and the close command all
   leave it open. It closes itself after SECONDS (default 30) and then returns 0:
     box_probe_stubborn [SECONDS]
   tests/app/box_probe.c must say that the box stayed open after its answer (its exit code 72) instead of finding the
   same box again, counting it as a new one and answering it again until its own time-out. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>

static INT_PTR CALLBACK stubborn_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  (void)wparam;
  switch (msg) {
    case WM_INITDIALOG:
      SetTimer(hwnd, 1, (UINT)lparam, NULL);
      return TRUE;
    case WM_TIMER:
      EndDialog(hwnd, 0);
      return TRUE;
    case WM_COMMAND: /* OK (a click) and Escape (IDCANCEL): ignored */
    case WM_CLOSE:
      return TRUE;
    default:
      return FALSE;
  }
}

/* Appends a string to the dialog template (UTF-16, with its terminating 0). */
static WORD* put_text(WORD* at, const wchar_t* text) {
  const size_t length = wcslen(text) + 1;
  memcpy(at, text, length * sizeof(WORD));
  return at + length;
}

int main(int argc, char** argv) {
  const double seconds = argc > 1 ? atof(argv[1]) : 30.0;
  if (seconds <= 0.0) return 64;
  /* the dialog template in memory: the dialog (no menu, the standard dialog class, a title, a font) and one button */
  static DWORD buffer[256];
  memset(buffer, 0, sizeof buffer);
  DLGTEMPLATE* dialog = (DLGTEMPLATE*)buffer;
  dialog->style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE | DS_MODALFRAME | DS_CENTER | DS_SETFONT;
  dialog->cdit = 1;
  dialog->cx = 160;
  dialog->cy = 60;
  WORD* at = (WORD*)(dialog + 1);
  *at++ = 0; /* no menu */
  *at++ = 0; /* the standard dialog class */
  at = put_text(at, L"box_probe test - a box that stays open");
  *at++ = 9; /* points */
  at = put_text(at, L"Segoe UI");
  at = (WORD*)(((ULONG_PTR)at + 3) & ~(ULONG_PTR)3); /* items start on a 4-byte boundary */
  DLGITEMTEMPLATE* button = (DLGITEMTEMPLATE*)at;
  button->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON;
  button->x = 55;
  button->y = 35;
  button->cx = 50;
  button->cy = 14;
  button->id = IDOK;
  at = (WORD*)(button + 1);
  *at++ = 0xFFFF;
  *at++ = 0x0080; /* the Button class */
  at = put_text(at, L"OK");
  *at++ = 0; /* no creation data */
  return (int)DialogBoxIndirectParamW(GetModuleHandleW(NULL), dialog, NULL, stubborn_proc,
                                      (LPARAM)(seconds * 1000.0));
}
