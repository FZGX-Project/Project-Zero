// Helpers of the crash and hang reports; see crash_util.h.
#include "crash_util.h"

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#define FZGX_HAVE_CXXABI 1
#endif

#ifdef _WIN32
#include <chrono>
#include <mutex>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// after windows.h
#include <dbghelp.h>
#else
#include <dlfcn.h>
#endif
#if defined(__linux__)
#include <elf.h>
#include <link.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#endif

#include "card/storage.h"

namespace fzgx::app::crash {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;

std::string format_address(const CodeAddress& a) {
  char buf[96];
  if (a.module == "?") {
    std::snprintf(buf, sizeof buf, "0x%016llx (in no module)", (unsigned long long)a.address);
    return buf;
  }
  std::snprintf(buf, sizeof buf, "%s+0x%llx", a.module.c_str(), (unsigned long long)a.offset);
  std::string s = buf;
  if (!a.function.empty()) {
    std::snprintf(buf, sizeof buf, "+0x%llx", (unsigned long long)a.function_offset);
    s += "  " + std::string(a.guessed ? "(nearest export) " : "") + a.function + buf;
  }
  return s;
}

std::string demangle(const std::string& name) {
#ifdef FZGX_HAVE_CXXABI
  if (name.size() > 2 && name[0] == '_' && name[1] == 'Z') {
    int status = 0;
    char* out = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
    if (out && status == 0) {
      std::string s = out;
      std::free(out);
      return s;
    }
    std::free(out);
  }
#endif
  return name;
}

// ---- PE files -----------------------------------------------------------------------------------------------------

namespace {

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t rd32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

bool read_at(std::FILE* f, uint64_t at, void* out, size_t n) {
#ifdef _WIN32
  if (_fseeki64(f, static_cast<long long>(at), SEEK_SET) != 0) return false;
#else
  if (fseeko(f, static_cast<off_t>(at), SEEK_SET) != 0) return false;
#endif
  return std::fread(out, 1, n, f) == n;
}

}  // namespace

bool SymbolTable::load_pe(const std::string& path_utf8) {
  symbols_.clear();
  code_sections_.clear();
  const fs::path path = storage::from_utf8(path_utf8);
#ifdef _WIN32
  std::FILE* f = _wfopen(path.c_str(), L"rb");
#else
  std::FILE* f = std::fopen(path.c_str(), "rb");
#endif
  if (!f) return false;
  struct Closer {
    std::FILE* f;
    ~Closer() { std::fclose(f); }
  } closer{f};
  uint8_t dos[64];
  if (!read_at(f, 0, dos, sizeof dos) || dos[0] != 'M' || dos[1] != 'Z') return false;
  const uint32_t pe = rd32(dos + 0x3C);
  uint8_t hdr[24];
  if (!read_at(f, pe, hdr, sizeof hdr) || std::memcmp(hdr, "PE\0\0", 4) != 0) return false;
  const uint8_t* fh = hdr + 4;  // IMAGE_FILE_HEADER
  const uint16_t sections = rd16(fh + 2);
  const uint32_t symtab = rd32(fh + 8);
  const uint32_t nsyms = rd32(fh + 12);
  const uint16_t opt_size = rd16(fh + 16);
  if (symtab == 0 || nsyms == 0 || nsyms > (64u << 20) / 18) return false;
  // section headers: which section numbers hold code, and their RVAs
  std::vector<uint8_t> sh(static_cast<size_t>(sections) * 40);
  if (!read_at(f, pe + 24 + opt_size, sh.data(), sh.size())) return false;
  std::vector<uint32_t> section_rva(sections);
  std::vector<bool> section_code(sections);
  for (uint16_t i = 0; i < sections; i++) {
    const uint8_t* s = &sh[i * 40u];
    section_rva[i] = rd32(s + 12);
    const uint32_t characteristics = rd32(s + 36);
    section_code[i] = (characteristics & (0x20u /*CNT_CODE*/ | 0x20000000u /*MEM_EXECUTE*/)) != 0;
    if (section_code[i]) code_sections_.emplace_back(section_rva[i], section_rva[i] + rd32(s + 8));
  }
  // the symbols (18 bytes each), then the string table (its size first)
  std::vector<uint8_t> syms(static_cast<size_t>(nsyms) * 18);
  if (!read_at(f, symtab, syms.data(), syms.size())) return false;
  uint8_t size4[4];
  std::vector<char> strings;
  if (read_at(f, symtab + syms.size(), size4, 4)) {
    const uint32_t n = rd32(size4);
    if (n > 4 && n < (256u << 20)) {
      strings.resize(n);
      if (!read_at(f, symtab + syms.size(), strings.data(), n)) strings.clear();
    }
  }
  for (uint32_t i = 0; i < nsyms; i++) {
    const uint8_t* s = &syms[i * 18u];
    const uint32_t value = rd32(s + 8);
    const int16_t section = static_cast<int16_t>(rd16(s + 12));
    const uint8_t storage_class = s[16];
    const uint8_t aux = s[17];
    i += aux;
    // defined external or file-local (static) symbols of a code section
    if (section <= 0 || section > sections || !section_code[section - 1]) continue;
    if (storage_class != 2 /*EXTERNAL*/ && storage_class != 3 /*STATIC*/) continue;
    std::string name;
    if (rd32(s) == 0) {
      const uint32_t at = rd32(s + 4);
      if (at >= strings.size()) continue;
      name = std::string(&strings[at], strnlen(&strings[at], strings.size() - at));
    } else {
      name = std::string(reinterpret_cast<const char*>(s), strnlen(reinterpret_cast<const char*>(s), 8));
    }
    if (name.empty() || name[0] == '.' || (storage_class == 3 && value == 0 && aux > 0)) continue;  // sections
    symbols_.emplace_back(section_rva[section - 1] + value, std::move(name));
  }
  std::stable_sort(symbols_.begin(), symbols_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  return !symbols_.empty();
}

#if defined(__linux__)
bool SymbolTable::load_elf(const std::string& path_utf8) {
  symbols_.clear();
  code_sections_.clear();
  std::FILE* f = std::fopen(path_utf8.c_str(), "rb");
  if (!f) return false;
  struct Closer {
    std::FILE* f;
    ~Closer() { std::fclose(f); }
  } closer{f};
  Elf64_Ehdr eh;
  if (!read_at(f, 0, &eh, sizeof eh) || std::memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 ||
      eh.e_ident[EI_CLASS] != ELFCLASS64 || eh.e_ident[EI_DATA] != ELFDATA2LSB ||
      eh.e_shentsize != sizeof(Elf64_Shdr) || eh.e_phentsize != sizeof(Elf64_Phdr)) {
    return false;
  }
  // the image's start, where dladdr's base is: the page of the lowest loaded address (0 for a position-independent
  // program or a library, whose symbols count from the image's start; the link address for a program at a fixed one)
  const uint64_t page = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
  uint64_t image_start = UINT64_MAX;
  for (uint16_t i = 0; i < eh.e_phnum; i++) {
    Elf64_Phdr ph;
    if (!read_at(f, eh.e_phoff + uint64_t{i} * sizeof ph, &ph, sizeof ph)) return false;
    if (ph.p_type == PT_LOAD) image_start = std::min(image_start, ph.p_vaddr & ~(page - 1));
  }
  if (image_start == UINT64_MAX) return false;
  std::vector<Elf64_Shdr> sections(eh.e_shnum);
  if (sections.empty() || !read_at(f, eh.e_shoff, sections.data(), sections.size() * sizeof(Elf64_Shdr))) return false;
  for (const Elf64_Shdr& s : sections) {
    if ((s.sh_flags & SHF_EXECINSTR) != 0 && s.sh_addr >= image_start) {
      code_sections_.emplace_back(static_cast<uint32_t>(s.sh_addr - image_start),
                                  static_cast<uint32_t>(s.sh_addr - image_start + s.sh_size));
    }
  }
  for (const Elf64_Shdr& s : sections) {
    if (s.sh_type != SHT_SYMTAB || s.sh_entsize != sizeof(Elf64_Sym) || s.sh_link >= sections.size()) continue;
    const Elf64_Shdr& names = sections[s.sh_link];
    constexpr uint64_t kMaxTableBytes = 256u << 20;  // (a damaged header must not make the report allocate gigabytes)
    if (s.sh_size > kMaxTableBytes || names.sh_size > kMaxTableBytes) return false;
    std::vector<Elf64_Sym> syms(s.sh_size / sizeof(Elf64_Sym));
    std::vector<char> strings(names.sh_size);
    if (!read_at(f, s.sh_offset, syms.data(), syms.size() * sizeof(Elf64_Sym)) ||
        !read_at(f, names.sh_offset, strings.data(), strings.size())) {
      return false;
    }
    // the defined functions, global and file-local (static)
    for (const Elf64_Sym& sym : syms) {
      if (ELF64_ST_TYPE(sym.st_info) != STT_FUNC || sym.st_shndx == SHN_UNDEF || sym.st_value < image_start) continue;
      if (sym.st_name >= strings.size()) continue;
      std::string name(&strings[sym.st_name], strnlen(&strings[sym.st_name], strings.size() - sym.st_name));
      if (!name.empty()) symbols_.emplace_back(static_cast<uint32_t>(sym.st_value - image_start), std::move(name));
    }
  }
  std::stable_sort(symbols_.begin(), symbols_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  return !symbols_.empty();
}
#endif

const std::string* SymbolTable::find(uint64_t rva, uint64_t& offset) const {
  bool in_code = false;
  for (const auto& [lo, hi] : code_sections_) in_code |= rva >= lo && rva < hi;
  if (!in_code || symbols_.empty()) return nullptr;
  auto it = std::upper_bound(symbols_.begin(), symbols_.end(), rva,
                             [](uint64_t v, const std::pair<uint32_t, std::string>& e) { return v < e.first; });
  if (it == symbols_.begin()) return nullptr;
  --it;
  // several names at one address (aliases): the first one stored is as good as any
  offset = rva - it->first;
  return &it->second;
}

std::string pe_build_id(const void* base) {
#ifdef _WIN32
  if (!base) return {};
  const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return {};
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(static_cast<const uint8_t*>(base) + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return {};
  const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
  if (dir.VirtualAddress == 0 || dir.Size < sizeof(IMAGE_DEBUG_DIRECTORY)) return {};
  const auto* dbg =
      reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(static_cast<const uint8_t*>(base) + dir.VirtualAddress);
  for (size_t i = 0; i < dir.Size / sizeof(IMAGE_DEBUG_DIRECTORY); i++) {
    if (dbg[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || dbg[i].AddressOfRawData == 0 || dbg[i].SizeOfData < 24) continue;
    const uint8_t* cv = static_cast<const uint8_t*>(base) + dbg[i].AddressOfRawData;
    if (std::memcmp(cv, "RSDS", 4) != 0) continue;
    GUID g;
    std::memcpy(&g, cv + 4, sizeof g);
    uint32_t age;
    std::memcpy(&age, cv + 20, sizeof age);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%08lX%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X%X", (unsigned long)g.Data1, g.Data2,
                  g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6],
                  g.Data4[7], age);
    return buf;
  }
#else
  (void)base;
#endif
  return {};
}

#if defined(__linux__)
namespace {

// The name and the contents of an ELF note are each padded to a multiple of 4 bytes (the ELF spec's note layout).
constexpr size_t kElfNoteAlign = 4;

// `bytes` rounded up to the note's padding.
size_t elf_note_padded(size_t bytes) { return (bytes + kElfNoteAlign - 1) & ~(kElfNoteAlign - 1); }

}  // namespace

std::string elf_build_id() {
  std::string id;
  // the first object dl_iterate_phdr reports is the program itself
  dl_iterate_phdr(
      [](dl_phdr_info* info, size_t, void* out) -> int {
        auto* result = static_cast<std::string*>(out);
        for (int i = 0; i < info->dlpi_phnum && result->empty(); i++) {
          const ElfW(Phdr)& ph = info->dlpi_phdr[i];
          if (ph.p_type != PT_NOTE) continue;
          const auto* p = reinterpret_cast<const uint8_t*>(info->dlpi_addr + ph.p_vaddr);
          size_t at = 0;
          while (at + sizeof(ElfW(Nhdr)) <= ph.p_memsz) {
            ElfW(Nhdr) note;
            std::memcpy(&note, p + at, sizeof note);
            const size_t name_at = at + sizeof note;
            const size_t desc_at = name_at + elf_note_padded(note.n_namesz);
            const size_t next = desc_at + elf_note_padded(note.n_descsz);
            if (next > ph.p_memsz) break;
            // the note's name "GNU" with its terminating zero
            if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == sizeof "GNU" &&
                std::memcmp(p + name_at, "GNU", sizeof "GNU") == 0) {
              static const char kHex[] = "0123456789abcdef";
              for (size_t k = 0; k < note.n_descsz; k++) {  // each byte as two hex digits, the high one first
                result->push_back(kHex[p[desc_at + k] >> 4]);
                result->push_back(kHex[p[desc_at + k] & 15]);
              }
              break;
            }
            at = next;
          }
        }
        return 1;  // only the program
      },
      &id);
  return id;
}
#endif

#ifdef __APPLE__
std::string macho_build_id() {
  const auto* header = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(0));  // the program itself
  if (!header || header->magic != MH_MAGIC_64) return {};
  const auto* at = reinterpret_cast<const uint8_t*>(header + 1);
  for (uint32_t i = 0; i < header->ncmds; i++) {
    const auto* command = reinterpret_cast<const load_command*>(at);
    if (command->cmd == LC_UUID) {
      std::string id;
      for (const uint8_t byte : reinterpret_cast<const uuid_command*>(at)->uuid) {
        char hex[3];
        std::snprintf(hex, sizeof hex, "%02X", byte);
        id += hex;
      }
      return id;
    }
    at += command->cmdsize;
  }
  return {};
}

std::string macho_program_file() {
  char path[4096];
  uint32_t size = sizeof path;
  if (_NSGetExecutablePath(path, &size) != 0) return {};
  std::error_code ec;
  const fs::path real = fs::canonical(path, ec);
  return ec ? path : real.string();
}
#endif

const char* exception_text(uint32_t code) {
  static const struct {
    uint32_t code;
    const char* name;
  } kNames[] = {
      {0xC0000005u, "EXCEPTION_ACCESS_VIOLATION"},
      {0xC0000006u, "EXCEPTION_IN_PAGE_ERROR"},
      {0xC00000FDu, "EXCEPTION_STACK_OVERFLOW"},
      {0xC000001Du, "EXCEPTION_ILLEGAL_INSTRUCTION"},
      {0xC0000096u, "EXCEPTION_PRIV_INSTRUCTION"},
      {0xC0000094u, "EXCEPTION_INT_DIVIDE_BY_ZERO"},
      {0xC0000095u, "EXCEPTION_INT_OVERFLOW"},
      {0xC000008Cu, "EXCEPTION_ARRAY_BOUNDS_EXCEEDED"},
      {0xC000008Du, "EXCEPTION_FLT_DENORMAL_OPERAND"},
      {0xC000008Eu, "EXCEPTION_FLT_DIVIDE_BY_ZERO"},
      {0xC000008Fu, "EXCEPTION_FLT_INEXACT_RESULT"},
      {0xC0000090u, "EXCEPTION_FLT_INVALID_OPERATION"},
      {0xC0000091u, "EXCEPTION_FLT_OVERFLOW"},
      {0xC0000092u, "EXCEPTION_FLT_STACK_CHECK"},
      {0xC0000093u, "EXCEPTION_FLT_UNDERFLOW"},
      {0x80000002u, "EXCEPTION_DATATYPE_MISALIGNMENT"},
      {0x80000003u, "EXCEPTION_BREAKPOINT"},
      {0x80000004u, "EXCEPTION_SINGLE_STEP"},
      {0x80000001u, "EXCEPTION_GUARD_PAGE"},
      {0xC0000008u, "EXCEPTION_INVALID_HANDLE"},
      {0xC0000025u, "EXCEPTION_NONCONTINUABLE_EXCEPTION"},
      {0xC0000026u, "EXCEPTION_INVALID_DISPOSITION"},
      {0xC0000374u, "STATUS_HEAP_CORRUPTION"},
      {0xC0000409u, "STATUS_STACK_BUFFER_OVERRUN"},
      {0xC0000420u, "STATUS_ASSERTION_FAILURE"},
      {0x20474343u, "uncaught C++ exception (GCC / clang runtime)"},
      {0xE06D7363u, "uncaught C++ exception (MSVC runtime)"},
      {kCodeFatalError, "fatal error (no exception: OSPanic, not decompiled yet, abort, std::terminate)"},
      {kCodeHang, "hang (no exception: the watchdog saw no new picture)"},
  };
  for (const auto& n : kNames) {
    if (n.code == code) return n.name;
  }
  return nullptr;
}

std::string exception_name(uint32_t code) {
  if (const char* text = exception_text(code)) return text;
  char buf[32];
  std::snprintf(buf, sizeof buf, "exception 0x%08X", code);
  return buf;
}

std::string signal_name(int sig) {
  if (const char* text = signal_text(sig)) return text;
  char buf[32];
  std::snprintf(buf, sizeof buf, "signal %d", sig);
  return buf;
}

const char* signal_text(int sig) {
  switch (sig) {
    case SIGSEGV:
      return "SIGSEGV (segmentation fault: a bad memory access)";
    case SIGILL:
      return "SIGILL (illegal instruction)";
    case SIGFPE:
      return "SIGFPE (arithmetic error)";
    case SIGABRT:
      return "SIGABRT (abort)";
#ifdef SIGBUS
    case SIGBUS:
      return "SIGBUS (bus error: a bad memory access)";
#endif
#ifdef SIGTRAP
    case SIGTRAP:
      return "SIGTRAP (trap)";
#endif
    default:
      return nullptr;
  }
}

// ---- describing addresses -----------------------------------------------------------------------------------------

struct Symbolizer::Module {
  uint64_t base = 0, size = 0;
  std::string path, name, build_id;
  SymbolTable table;
  bool has_table = false;
};

#ifdef _WIN32
namespace {
// dbghelp is single-threaded and is initialized once per process (a second SymInitialize for the same process fails):
// every Symbolizer (crash and hang reports, the stall catcher's watchdog thread) shares one initialization, taken
// under this lock; the crash reports' minidump takes it too (dbghelp_mutex()).
std::timed_mutex g_dbghelp_mu;
bool g_dbghelp_initialized = false;
}  // namespace

std::timed_mutex& dbghelp_mutex() { return g_dbghelp_mu; }
#endif

Symbolizer::Symbolizer() = default;

Symbolizer::~Symbolizer() {
  for (Module* m : modules_) delete m;
}

CodeAddress Symbolizer::describe(uint64_t address) {
  CodeAddress a;
  a.address = address;
  a.offset = address;
#ifdef _WIN32
  HMODULE h = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(address), &h) ||
      !h) {
    return a;
  }
  const uint64_t base = reinterpret_cast<uint64_t>(h);
  Module* m = nullptr;
  for (Module* x : modules_) {
    if (x->base == base) m = x;
  }
  bool new_module = false;
  if (!m) {
    m = new Module;
    m->base = base;
    wchar_t wpath[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(h, wpath, static_cast<DWORD>(sizeof wpath / sizeof wpath[0]));
    m->path = storage::to_utf8(fs::path(std::wstring(wpath, n)));
    m->name = storage::to_utf8(fs::path(std::wstring(wpath, n)).filename());
    m->has_table = m->table.load_pe(m->path);
    modules_.push_back(m);
    new_module = true;
  }
  a.module = m->name;
  a.module_path = m->path;
  a.module_base = base;
  a.offset = address - base;
  uint64_t off = 0;
  if (m->has_table) {
    if (const std::string* name = m->table.find(a.offset, off)) {
      a.function = demangle(*name);
      a.function_offset = off;
    }
    return a;
  }
  // no symbol table in the module: dbghelp (a PDB next to it, or the module's exports); a lock that is not free within
  // 2 s (a thread stopped while it held it) leaves the name out
  std::unique_lock<std::timed_mutex> lock(g_dbghelp_mu, std::chrono::seconds(2));
  if (!lock.owns_lock()) return a;
  if (!g_dbghelp_initialized) {
    const std::string dir = storage::to_utf8(fs::path(storage::from_utf8(m->path)).parent_path());
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    g_dbghelp_initialized = SymInitialize(GetCurrentProcess(), dir.c_str(), TRUE) != FALSE;
    if (!g_dbghelp_initialized) return a;
    dbghelp_ready_ = true;
  } else if (!dbghelp_ready_ || new_module) {
    // initialized before (by another Symbolizer, or before this module was loaded): dbghelp learns the modules
    // loaded since
    SymRefreshModuleList(GetCurrentProcess());
    dbghelp_ready_ = true;
  }
  alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512];
  auto* info = reinterpret_cast<SYMBOL_INFO*>(buf);
  std::memset(buf, 0, sizeof buf);
  info->SizeOfStruct = sizeof(SYMBOL_INFO);
  info->MaxNameLen = 511;
  DWORD64 displacement = 0;
  if (SymFromAddr(GetCurrentProcess(), address, &displacement, info)) {
    a.function = std::string(info->Name, strnlen(info->Name, info->NameLen));
    a.function_offset = displacement;
    IMAGEHLP_MODULE64 mi{};
    mi.SizeOfStruct = sizeof mi;
    a.guessed = SymGetModuleInfo64(GetCurrentProcess(), address, &mi) && mi.SymType == SymExport;
  }
#elif defined(__linux__)
  Dl_info info{};
  if (!dladdr(reinterpret_cast<void*>(address), &info) || !info.dli_fbase) return a;
  const uint64_t base = reinterpret_cast<uint64_t>(info.dli_fbase);
  Module* m = nullptr;
  for (Module* x : modules_) {
    if (x->base == base) m = x;
  }
  if (!m) {
    m = new Module;
    m->base = base;
    m->path = info.dli_fname ? info.dli_fname : "?";
    // the program itself: dladdr gives the name it was started by (maybe relative to a folder left since)
    Dl_info own{};
    if (dladdr(reinterpret_cast<void*>(&format_address), &own) && own.dli_fbase == info.dli_fbase) {
      char buf[4096];
      const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
      if (n > 0) m->path.assign(buf, static_cast<size_t>(n));
    }
    m->name = fs::path(m->path).filename().string();
    m->has_table = m->table.load_elf(m->path);
    modules_.push_back(m);
  }
  a.module = m->name;
  a.module_path = m->path;
  a.module_base = base;
  a.offset = address - base;
  uint64_t off = 0;
  if (m->has_table) {
    if (const std::string* name = m->table.find(a.offset, off)) {
      a.function = demangle(*name);
      a.function_offset = off;
      return a;
    }
  }
  if (info.dli_sname && info.dli_saddr) {
    a.function = demangle(info.dli_sname);
    a.function_offset = address - reinterpret_cast<uint64_t>(info.dli_saddr);
    a.guessed = true;
  }
#else
  Dl_info info{};
  if (!dladdr(reinterpret_cast<void*>(address), &info) || !info.dli_fbase) return a;
  a.module_path = info.dli_fname ? info.dli_fname : "?";
  a.module = fs::path(a.module_path).filename().string();
  a.module_base = reinterpret_cast<uint64_t>(info.dli_fbase);
  a.offset = address - a.module_base;
  if (info.dli_sname && info.dli_saddr) {
    a.function = demangle(info.dli_sname);
    a.function_offset = address - reinterpret_cast<uint64_t>(info.dli_saddr);
  }
#endif
  return a;
}

// ---- stack walks --------------------------------------------------------------------------------------------------

size_t walk_stack(const void* context, uint64_t* out, size_t max) {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
  CONTEXT ctx;
  std::memcpy(&ctx, context, sizeof ctx);
  size_t n = 0;
  auto readable = [](uint64_t at, void* value, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(at), value, size, &got) && got == size;
  };
  while (n < max && ctx.Rip) {
    out[n++] = ctx.Rip;
    const DWORD64 last_sp = ctx.Rsp;
    DWORD64 image_base = 0;
    PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &image_base, nullptr);
    if (!fn) {
      // no unwind data: a leaf function, a call to a bad address, or an assembly helper that pushed a few registers
      // first (___chkstk_ms of a stack overflow): the return address is one of the top stack slots - the first
      // value that points just after a call instruction in code with unwind data. Deeper down this means unknown
      // code: stop rather than guess.
      if (n > 1) break;
      bool found = false;
      for (int slot = 0; slot < 8 && !found; slot++) {
        DWORD64 ret = 0;
        if (!readable(ctx.Rsp + 8 * slot, &ret, sizeof ret)) break;
        DWORD64 base = 0;
        uint8_t code[7];
        if (ret < 8 || !RtlLookupFunctionEntry(ret, &base, nullptr) || !readable(ret - 7, code, sizeof code)) continue;
        // e8 rel32 (5 bytes), ff /2 with a register (2-3 bytes), ff 15 disp32 / ff /2 with a displacement (6-7)
        const bool after_call =
            code[2] == 0xE8 || code[5] == 0xFF || code[4] == 0xFF || code[1] == 0xFF || code[0] == 0xFF;
        if (!after_call) continue;
        ctx.Rip = ret;
        ctx.Rsp += 8 * (slot + 1);
        found = true;
      }
      if (!found) break;
      continue;
    }
    uint64_t probe[2];
    if (!readable(ctx.Rsp, probe, sizeof probe)) break;  // a damaged stack pointer: the unwind would fault
    void* handler_data = nullptr;
    DWORD64 establisher = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, ctx.Rip, fn, &ctx, &handler_data, &establisher, nullptr);
    if (ctx.Rsp <= last_sp && n > 1) break;  // no progress: a damaged stack
  }
  return n;
#else
  (void)context;
  (void)out;
  (void)max;
  return 0;
#endif
}

}  // namespace fzgx::app::crash
