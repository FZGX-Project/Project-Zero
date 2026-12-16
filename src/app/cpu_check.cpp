// The processor check at startup (cpu_check.h). Compiled without -mfma / /arch:AVX2: it must run on any x86-64
// processor.
#include "cpu_check.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64)
#define FZGX_CPU_X86_64 1
#if defined(_MSC_VER) && !defined(__clang__)
#include <immintrin.h>
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

namespace fzgx::app {
namespace {

#ifdef FZGX_CPU_X86_64
// cpuid leaf 1: ECX bit 12 FMA, bit 27 OSXSAVE (the operating system uses XSAVE), bit 28 AVX.
constexpr uint32_t kCpuidFma = 1u << 12;
constexpr uint32_t kCpuidOsxsave = 1u << 27;
constexpr uint32_t kCpuidAvx = 1u << 28;

bool cpuid1_ecx(uint32_t& ecx) {
#if defined(_MSC_VER) && !defined(__clang__)
  int regs[4];
  __cpuid(regs, 0);
  if (regs[0] < 1) return false;
  __cpuid(regs, 1);
  ecx = static_cast<uint32_t>(regs[2]);
  return true;
#else
  unsigned eax, ebx, c, edx;
  if (!__get_cpuid(1, &eax, &ebx, &c, &edx)) return false;
  ecx = c;
  return true;
#endif
}

// XCR0 (only valid when OSXSAVE is set): bit 1 the SSE registers, bit 2 the upper halves of the AVX registers are
// saved by the operating system.
uint64_t xcr0() {
#if defined(_MSC_VER) && !defined(__clang__)
  return _xgetbv(0);
#else
  uint32_t lo, hi;
  __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
  return (static_cast<uint64_t>(hi) << 32) | lo;
#endif
}

bool has_fma3_with_os_support() {
  uint32_t ecx = 0;
  if (!cpuid1_ecx(ecx)) return false;
  if ((ecx & (kCpuidFma | kCpuidOsxsave | kCpuidAvx)) != (kCpuidFma | kCpuidOsxsave | kCpuidAvx)) return false;
  return (xcr0() & 0x6) == 0x6;
}
#endif

}  // namespace

bool cpu_can_run_game(std::string& message) {
  bool ok = true;
#ifdef FZGX_CPU_X86_64
  ok = has_fma3_with_os_support();
#endif
  const char* fake = std::getenv("FZGX_FAKE_CPU_WITHOUT_FMA");
  if (fake && std::strcmp(fake, "1") == 0) ok = false;
  if (ok) return true;
  message =
      "This processor cannot run Project Zero: the game needs an x86-64 processor with the FMA3 instructions (Intel "
      "Core from Haswell, 2013, on; AMD from Piledriver, 2012, on; some low-cost Pentium, Celeron and Atom models "
      "lack them). It computes with them to get the GameCube's results exactly; this processor or operating system "
      "does not offer them.";
  return false;
}

}  // namespace fzgx::app
