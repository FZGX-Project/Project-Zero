// The crash reports' helpers (src/app/crash_util.h): exception and signal names, address formatting, demangling, and
// on Windows the program's own symbol table (functions named from the PE file), address descriptions, the build id
// and stack walks from a captured register state (Linux: the ELF ones, no stack walks) - checked on this test itself.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "crash_util.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

using namespace fzgx::app::crash;

static void test_names() {
  CHECK(exception_name(0xC0000005u) == "EXCEPTION_ACCESS_VIOLATION");
  CHECK(exception_name(0xC00000FDu) == "EXCEPTION_STACK_OVERFLOW");
  CHECK(exception_name(0x12345678u) == "exception 0x12345678");
  CHECK(exception_text(0x12345678u) == nullptr);
  CHECK(std::string(exception_text(kCodeHang)).find("hang") == 0);
  CHECK(signal_name(11).find("SIGSEGV") == 0 || signal_name(11).find("signal") == 0);  // 11 is SIGSEGV everywhere
  CHECK(signal_name(12345) == "signal 12345");
  CHECK(demangle("_Z3fooi") == "foo(int)");
  CHECK(demangle("game_main") == "game_main");
  CodeAddress a;
  a.address = 0x7ff612345678;
  CHECK(format_address(a) == "0x00007ff612345678 (in no module)");
  a.module = "ProjectZero.exe";
  a.module_base = 0x7ff600000000;
  a.offset = 0x12345678;
  CHECK(format_address(a) == "ProjectZero.exe+0x12345678");
  a.function = "car_update";
  a.function_offset = 0x1a;
  CHECK(format_address(a) == "ProjectZero.exe+0x12345678  car_update+0x1a");
  a.guessed = true;
  CHECK(format_address(a) == "ProjectZero.exe+0x12345678  (nearest export) car_update+0x1a");
}

#ifdef _WIN32
extern "C" NOINLINE int test_crash_marker(int x) {
  volatile int y = x * 3;
  return y + 1;
}

static std::vector<uint64_t> g_walked;

extern "C" NOINLINE void test_crash_inner(int depth) {
  CONTEXT ctx;
  RtlCaptureContext(&ctx);
  uint64_t frames[32];
  const size_t n = walk_stack(&ctx, frames, 32);
  g_walked.assign(frames, frames + n);
  volatile int keep = depth;  // not a tail call
  (void)keep;
}

extern "C" NOINLINE void test_crash_outer(int depth) {
  test_crash_inner(depth + 1);
  volatile int keep = depth;
  (void)keep;
}

static NOINLINE void test_symbols() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  char utf8[MAX_PATH * 3];
  WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(n), utf8, sizeof utf8, nullptr, nullptr);
  utf8[WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(n), nullptr, 0, nullptr, nullptr)] = 0;
  // the symbol table of this program
  SymbolTable table;
  CHECK(table.load_pe(utf8));
  CHECK(table.size() > 100);
  const uint64_t base = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
  const uint64_t marker = reinterpret_cast<uint64_t>(&test_crash_marker);
  uint64_t off = 99;
  const std::string* name = table.find(marker - base + 5, off);
  CHECK(name && *name == "test_crash_marker" && off == 5);
  CHECK(table.find(0, off) == nullptr);  // the headers: no code
  CHECK(!SymbolTable().load_pe("no such file.exe"));
  // described addresses
  Symbolizer sym;
  const CodeAddress a = sym.describe(marker + 2);
  CHECK(a.module == "test_crash.exe");
  CHECK(a.offset == marker + 2 - base && a.module_base == base);
  CHECK(a.function == "test_crash_marker" && a.function_offset == 2 && !a.guessed);
  const CodeAddress cpp = sym.describe(reinterpret_cast<uint64_t>(&test_names));
  CHECK(cpp.function == "test_names()");  // demangled
  const CodeAddress k32 = sym.describe(reinterpret_cast<uint64_t>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetTickCount"))));
  CHECK(_stricmp(k32.module.c_str(), "kernel32.dll") == 0 && !k32.function.empty());
  const CodeAddress none = sym.describe(0x10);
  CHECK(none.module == "?");
  // the build id (the CodeView record lld writes with debug information)
  const std::string id = pe_build_id(GetModuleHandleW(nullptr));
  CHECK(id.size() >= 33 && id.find_first_not_of("0123456789ABCDEF") == std::string::npos);
  CHECK(pe_build_id(nullptr).empty());
  std::printf("build id of this test: %s; %zu functions in its symbol table\n", id.c_str(), table.size());
  // a stack walk from a captured register state: inner, outer, test_symbols, main
  test_crash_outer(0);
  std::vector<std::string> names;
  for (size_t i = 0; i < g_walked.size(); i++) names.push_back(sym.describe(g_walked[i] - (i ? 1 : 0)).function);
  CHECK(names.size() >= 4);
  if (names.size() >= 4) {
    CHECK(names[0] == "test_crash_inner");
    CHECK(names[1] == "test_crash_outer");
    CHECK(names[2] == "test_symbols()");
  }
  bool has_main = false;
  for (const std::string& s : names) has_main |= s == "main";
  CHECK(has_main);
}
#endif

#if defined(__linux__)
#include <dlfcn.h>  // (here, below the checks that Windows runs too: their line numbers stay as they were)

// A function that only this file can name (no dynamic symbol: dladdr cannot name it, the ELF symbol table can).
static NOINLINE int test_crash_static_marker(int x) {
  volatile int y = x * 5;
  return y + 2;
}

// The ELF symbol table of this program and the addresses described with it.
static void test_elf_symbols() {
  SymbolTable table;
  CHECK(table.load_elf("/proc/self/exe"));
  CHECK(table.size() > 100);
  CHECK(!SymbolTable().load_elf("no such file"));
  Dl_info own{};
  CHECK(dladdr(reinterpret_cast<void*>(&test_crash_static_marker), &own) && own.dli_fbase);
  const uint64_t base = reinterpret_cast<uint64_t>(own.dli_fbase);
  const uint64_t marker = reinterpret_cast<uint64_t>(&test_crash_static_marker);
  uint64_t off = 99;
  const std::string* name = table.find(marker - base + 3, off);
  CHECK(name && *name == "_ZL24test_crash_static_markeri" && off == 3);
  CHECK(table.find(0, off) == nullptr);  // the headers: no code
  Symbolizer sym;
  const CodeAddress a = sym.describe(marker + 2);
  CHECK(a.module == "test_crash");
  CHECK(a.module_base == base && a.offset == marker + 2 - base);
  CHECK(a.function == "test_crash_static_marker(int)" && a.function_offset == 2 && !a.guessed);
  std::printf("%s\n", format_address(a).c_str());
  (void)test_crash_static_marker(1);
}

// the build id of the test itself (-Wl,--build-id=sha1: 20 bytes)
static void test_elf_build_id() {
  const std::string id = elf_build_id();
  CHECK(id.size() == 40 && id.find_first_not_of("0123456789abcdef") == std::string::npos);
  CHECK(elf_build_id() == id);
  std::printf("build id of this test: %s\n", id.c_str());
}
#endif

#ifdef __APPLE__
// the build id of the test itself (its LC_UUID) and its file
static void test_macho() {
  const std::string id = macho_build_id();
  CHECK(id.size() == 32 && id.find_first_not_of("0123456789ABCDEF") == std::string::npos);
  CHECK(macho_program_file().ends_with("/test_crash"));
  std::printf("build id of this test: %s\n", id.c_str());
}
#endif

int main() {
  test_names();
#ifdef _WIN32
  test_symbols();
#endif
#if defined(__linux__)
  test_elf_symbols();
  test_elf_build_id();
#endif
#ifdef __APPLE__
  test_macho();
#endif
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("crash report helpers: all checks passed\n");
  return 0;
}
