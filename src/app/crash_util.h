// Helpers of the crash and hang reports (crash.h, docs/DIAGNOSTICS.md "Crash and hang reports"), kept apart so that the
// unit tests (tests/app/test_crash.cpp) can check them without a crash: code addresses described as module+offset
// with the function's name (the program's own symbol table), stack walks, the names of exceptions and signals.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#ifdef _WIN32
#include <mutex>
#endif
#include <utility>
#include <vector>

namespace fzgx::app::crash {

// The exception codes of the minidumps of reports that have no exception of their own (Windows; the faulting thread's
// context is captured where the error was found): a fatal error (OSPanic, "not decompiled yet", abort,
// std::terminate) and a hang (the context of the thread that presented the last picture). "\xE0" + "FTL" / "HNG".
constexpr uint32_t kCodeFatalError = 0xE046544Cu;
constexpr uint32_t kCodeHang = 0xE0484E47u;

// A code address as reports show it: its module and its offset from the module's start (the RVA on Windows: what
// `llvm-symbolizer --relative-address` and lldb need), and the function when a symbol table names it.
struct CodeAddress {
  uint64_t address = 0;
  std::string module = "?";  // file name ("ProjectZero.exe"); "?" outside every module
  std::string module_path;   // full path (UTF-8)
  uint64_t module_base = 0;
  uint64_t offset = 0;   // address - module_base (the address itself outside every module)
  std::string function;  // demangled; "" when unknown
  uint64_t function_offset = 0;
  bool guessed = false;  // the name is the nearest exported symbol before the address (a guess)
};

// "ProjectZero.exe+0x6c6f4  game_main+0x4" (the function part only when known; "(nearest export)" when guessed).
std::string format_address(const CodeAddress& a);

// "_ZN4fzgx3app5crash5fatalEPKc" -> "fzgx::app::crash::fatal(char const*)"; other names unchanged.
std::string demangle(const std::string& name);

// The functions of a PE image's COFF symbol table (lld writes one with the program unless it is fully stripped; the
// play folder's copy keeps it, tools/package/make_play_folder.sh), read from the file: sorted by address (RVA). On
// Linux the same from an ELF file's .symtab, the addresses counted from the image's start in memory.
class SymbolTable {
 public:
  // false: no such file, not a PE image, or no symbol table.
  bool load_pe(const std::string& path_utf8);
#if defined(__linux__)
  // false: no such file, not a 64-bit little-endian ELF file, or no .symtab (a fully stripped file).
  bool load_elf(const std::string& path_utf8);
#endif
  // The function containing `rva` (the last symbol at or before it in a code section): its name (as stored, mangled)
  // and the distance from its start; nullptr when none.
  const std::string* find(uint64_t rva, uint64_t& offset) const;
  size_t size() const { return symbols_.size(); }

 private:
  std::vector<std::pair<uint32_t, std::string>> symbols_;     // (rva, name)
  std::vector<std::pair<uint32_t, uint32_t>> code_sections_;  // [rva, rva + size)
};

// The build id of a PE image in memory (its CodeView debug record: GUID and age, written by lld): 32 + n hex digits,
// e.g. "3D0A86C258AAE26C4C4C44205044422E1", as `llvm-readobj --coff-debug-directory` shows it ({GUID} and age);
// "" when the image has none. `base`: the module's start in memory.
std::string pe_build_id(const void* base);
#if defined(__linux__)
// The build id of the running program (its ELF note NT_GNU_BUILD_ID, -Wl,--build-id=sha1 in CMakeLists.txt): 40
// lowercase hex digits, as `readelf -n` and `file` show it; "" when the program has none. Reads the program headers
// with dl_iterate_phdr, which takes the loader's lock: not in a signal handler (crash.cpp reads it once at install).
std::string elf_build_id();
#endif

#ifdef __APPLE__
// The same for a Mach-O program: its LC_UUID, 32 uppercase hex digits, as `dwarfdump --uuid` shows it (without dashes).
std::string macho_build_id();
// The path of the running program's file; "" when the system does not say.
std::string macho_program_file();
#endif

// "EXCEPTION_ACCESS_VIOLATION" etc. for a Windows exception code ("exception 0x...." for unknown ones).
std::string exception_name(uint32_t code);
// "SIGSEGV (segmentation fault: a bad memory access)" etc. for a POSIX signal number ("signal N" for others).
std::string signal_name(int sig);
// The same without allocating (exception filters, signal handlers): a static text, nullptr when unknown.
const char* exception_text(uint32_t code);
const char* signal_text(int sig);

// Describes code addresses of this process (module, offset, function), with a cache of the modules' symbol tables.
// Windows: the module from the loader, the function from the module's COFF symbol table, else from dbghelp (PDB
// files of MSVC builds, the exports of system libraries); Linux: the module from dladdr, the function from the
// module's ELF symbol table (the program's static functions too), else dladdr's nearest exported symbol (a guess);
// elsewhere: dladdr. One object is not thread-safe; several
// objects on different threads are (dbghelp, initialized once per process, is used under dbghelp_mutex()). It
// allocates (use it on the report writer's or the watchdog's thread, not in a crashing thread).
class Symbolizer {
 public:
  Symbolizer();
  ~Symbolizer();
  CodeAddress describe(uint64_t address);

 private:
  struct Module;
  std::vector<Module*> modules_;
#ifdef _WIN32
  bool dbghelp_ready_ = false;  // dbghelp knows the modules loaded so far (describe)
#endif
};

#ifdef _WIN32
// The lock of every dbghelp call of the program (dbghelp is single-threaded): the Symbolizers and the crash reports'
// minidump (MiniDumpWriteDump).
std::timed_mutex& dbghelp_mutex();
#endif

// Stack walking (Windows x64): the return addresses of a thread from its register state (`context`: a CONTEXT),
// with the unwind tables every x64 module has (also mingw / clang code). The first entry is the context's
// instruction pointer. Reads the stack through ReadProcessMemory where it guesses (a call through a bad pointer), so
// a damaged stack ends the walk instead of faulting. No allocation: safe while other threads are suspended.
size_t walk_stack(const void* context, uint64_t* out, size_t max);

}  // namespace fzgx::app::crash
