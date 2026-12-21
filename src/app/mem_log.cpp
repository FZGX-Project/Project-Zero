// Development: memory and resource log of a long session (mem_log.h).
#include "mem_log.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <set>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// after windows.h
#include <psapi.h>
#include <tlhelp32.h>
#elif defined(__linux__)
#include <dirent.h>
#elif defined(__APPLE__)
#include <libproc.h>
#include <mach/mach.h>
#include <unistd.h>
#endif

#include "audio/audio_port.h"
#include "cri/cri_port.h"
#include "dev_memory.h"
#include "port.h"
#include "render.h"

namespace fzgx::app {

namespace {

std::FILE* g_csv = nullptr;
std::string g_path;
long g_every = 600;
std::set<long> g_histo_frames;  // FZGX_HEAP_HISTO
int32_t g_last_mode = -1000, g_last_submode = -1000, g_last_race = -1000;

struct ProcessUsage {
  double private_mb = 0, working_set_mb = 0;
  double heap_mb = 0;         // bytes allocated from the process's heaps (malloc / new and the libraries' own heaps)
  double heap_commit_mb = 0;  // ... and committed for them
  // committed address space by kind (VirtualQuery): private (heaps, VirtualAlloc, stacks, driver memory), mapped
  // (file mappings and shared sections, e.g. video memory mapped by the graphics driver); regions of private memory
  double vm_private_mb = 0, vm_mapped_mb = 0;
  long vm_private_regions = 0;
  long handles = 0, threads = 0;
};

ProcessUsage process_usage() {
  ProcessUsage u;
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX pmc{};
  pmc.cb = sizeof pmc;
  if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc)) {
    u.private_mb = (double)pmc.PrivateUsage / (1024.0 * 1024.0);
    u.working_set_mb = (double)pmc.WorkingSetSize / (1024.0 * 1024.0);
  }
  MEMORY_BASIC_INFORMATION mbi;
  for (const uint8_t* a = nullptr; VirtualQuery(a, &mbi, sizeof mbi) == sizeof mbi;
       a = static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize) {
    if (mbi.State != MEM_COMMIT) continue;
    const double mb = (double)mbi.RegionSize / (1024.0 * 1024.0);
    if (mbi.Type == MEM_PRIVATE)
      u.vm_private_mb += mb, u.vm_private_regions++;
    else if (mbi.Type == MEM_MAPPED)
      u.vm_mapped_mb += mb;
  }
  HANDLE heaps[64];
  const DWORD nheaps = GetProcessHeaps(64, heaps);
  for (DWORD i = 0; i < nheaps && i < 64; i++) {
    HEAP_SUMMARY hs{};
    hs.cb = sizeof hs;
    if (HeapSummary(heaps[i], 0, &hs)) {
      u.heap_mb += (double)hs.cbAllocated / (1024.0 * 1024.0);
      u.heap_commit_mb += (double)hs.cbCommitted / (1024.0 * 1024.0);
    }
  }
  DWORD handles = 0;
  if (GetProcessHandleCount(GetCurrentProcess(), &handles)) u.handles = (long)handles;
  const DWORD pid = GetCurrentProcessId();
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    THREADENTRY32 te{};
    te.dwSize = sizeof te;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
      if (te.th32OwnerProcessID == pid) u.threads++;
    CloseHandle(snap);
  }
#elif defined(__linux__)
  if (std::FILE* f = std::fopen("/proc/self/status", "r")) {
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
      long v = 0;
      if (std::sscanf(line, "RssAnon: %ld", &v) == 1) u.private_mb = v / 1024.0;
      if (std::sscanf(line, "VmRSS: %ld", &v) == 1) u.working_set_mb = v / 1024.0;
      if (std::sscanf(line, "Threads: %ld", &v) == 1) u.threads = v;
    }
    std::fclose(f);
  }
  if (DIR* d = opendir("/proc/self/fd")) {
    while (readdir(d)) u.handles++;
    closedir(d);
    u.handles -= 3;  // ".", ".." and the directory itself
  }
#elif defined(__APPLE__)
  // macOS: the memory as Activity Monitor counts it (the physical footprint), the resident size, the threads and the
  // open files
  task_vm_info_data_t vm{};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm), &count) == KERN_SUCCESS) {
    u.private_mb = (double)vm.phys_footprint / (1024.0 * 1024.0);
    u.working_set_mb = (double)vm.resident_size / (1024.0 * 1024.0);
  }
  proc_taskinfo task{};
  if (proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, &task, sizeof task) == (int)sizeof task) {
    u.threads = task.pti_threadnum;
  }
  proc_fdinfo files[1024];
  const int bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, files, sizeof files);
  if (bytes > 0) u.handles = bytes / (long)sizeof files[0];
#endif
  return u;
}

// FZGX_HEAP_HISTO=F1,F2,...: at these frames, the busy blocks of the process heap (malloc / new) by size, written to
// <mem log>.heap_<frame>.csv; two of them taken at the same place of a repeated cycle show what piles up.
void write_heap_histogram(long frame) {
#ifdef _WIN32
  std::map<size_t, long> by_size;
  HANDLE heap = GetProcessHeap();
  if (!HeapLock(heap)) return;
  PROCESS_HEAP_ENTRY e{};
  while (HeapWalk(heap, &e))
    if (e.wFlags & PROCESS_HEAP_ENTRY_BUSY) by_size[e.cbData]++;
  HeapUnlock(heap);
  const std::string path = g_path + ".heap_" + std::to_string(frame) + ".csv";
  if (std::FILE* f = std::fopen(path.c_str(), "w")) {
    std::fprintf(f, "size,count\n");
    for (const auto& [size, count] : by_size) std::fprintf(f, "%zu,%ld\n", size, count);
    std::fclose(f);
  }
  // the committed address space, region by region, with the heap (index of GetProcessHeaps) a region belongs to: a
  // region of one of its segments, or (0.8.1) one of its large blocks, which the heap reserves on their own
  // (VirtualAlloc) outside its segments
  std::map<uintptr_t, int> heap_of;        // region start -> heap index
  std::map<uintptr_t, int> heap_block_of;  // allocation base of a large block -> heap index
  HANDLE heaps[64];
  const DWORD nheaps = GetProcessHeaps(64, heaps);
  for (DWORD i = 0; i < nheaps && i < 64; i++) {
    if (!HeapLock(heaps[i])) continue;
    PROCESS_HEAP_ENTRY he{};
    const void* large[256];  // busy blocks of 256 KB or more (their allocation bases are looked up after the walk)
    size_t n_large = 0;
    while (HeapWalk(heaps[i], &he)) {
      if (he.wFlags & PROCESS_HEAP_REGION)
        heap_of[reinterpret_cast<uintptr_t>(he.lpData)] = (int)i;
      else if ((he.wFlags & PROCESS_HEAP_ENTRY_BUSY) && he.cbData >= (256u << 10) && n_large < std::size(large))
        large[n_large++] = he.lpData;
    }
    HeapUnlock(heaps[i]);
    MEMORY_BASIC_INFORMATION lb;
    for (size_t k = 0; k < n_large; k++)
      if (VirtualQuery(large[k], &lb, sizeof lb) == sizeof lb)
        heap_block_of[reinterpret_cast<uintptr_t>(lb.AllocationBase)] = (int)i;
  }
  // module: the file a mapped region maps (its name without the folder, e.g. a locale .nls file or a font; a comma or
  // semicolon becomes '_'), "-" for private memory and for a mapped section without a file (a shared section, video
  // memory mapped by the graphics driver). Images (the program and its DLLs) are not listed.
  if (std::FILE* f = std::fopen((g_path + ".vm_" + std::to_string(frame) + ".csv").c_str(), "w")) {
    std::fprintf(f, "alloc_base,base,size_kb,type,protect,heap,module\n");
    MEMORY_BASIC_INFORMATION mbi;
    for (const uint8_t* a = nullptr; VirtualQuery(a, &mbi, sizeof mbi) == sizeof mbi;
         a = static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize) {
      if (mbi.State != MEM_COMMIT || mbi.Type == MEM_IMAGE) continue;
      int heap = -1;
      auto it = heap_of.upper_bound(reinterpret_cast<uintptr_t>(mbi.BaseAddress));
      if (it != heap_of.begin() && std::prev(it)->first >= reinterpret_cast<uintptr_t>(mbi.AllocationBase))
        heap = std::prev(it)->second;
      const auto lb = heap_block_of.find(reinterpret_cast<uintptr_t>(mbi.AllocationBase));
      if (heap < 0 && lb != heap_block_of.end()) heap = lb->second;
      std::string module = "-";
      char mapped[MAX_PATH];
      if (mbi.Type == MEM_MAPPED &&
          K32GetMappedFileNameA(GetCurrentProcess(), mbi.BaseAddress, mapped, (DWORD)sizeof mapped) > 0) {
        module = mapped;
        if (const size_t slash = module.find_last_of("\\/"); slash != std::string::npos) module.erase(0, slash + 1);
        for (char& c : module)
          if (c == ',' || c == ';' || c == '\n' || c == '\r') c = '_';
        if (module.empty()) module = "-";
      }
      std::fprintf(f, "%p,%p,%zu,%s,0x%lx,%d,%s\n", mbi.AllocationBase, mbi.BaseAddress, (size_t)mbi.RegionSize / 1024,
                   mbi.Type == MEM_PRIVATE ? "private" : "mapped", (unsigned long)mbi.Protect, heap, module.c_str());
    }
    std::fclose(f);
  }
#else
  (void)frame;
#endif
}

void write_line(long frame, const char* why) {
  const ProcessUsage pu = process_usage();
  const port::SchedUsage su = port::sched_usage();
  const render::Resources rr = render::resources();
  const port::audio::Usage au = port::audio::usage();
  const port::cri::Usage cu = port::cri::usage();
  DevHeapStat heaps[16];
  const int32_t n = dev_heap_stats(heaps, 16);
  const int32_t resident = dev_resident_heap();
  int64_t res_free = 0, res_largest = 0, res_cells = 0, other_free = 0, other_cells = 0;
  std::string detail;
  for (int32_t i = 0; i < n; i++) {
    const DevHeapStat& h = heaps[i];
    if (h.heap == resident) {
      res_free = h.free_bytes, res_largest = h.largest_free, res_cells = h.used_cells;
    } else {
      other_free += h.free_bytes, other_cells += h.used_cells;
    }
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s%d:%d/%d/%d", detail.empty() ? "" : " ", h.heap, h.size / 1024,
                  h.free_bytes / 1024, h.used_cells);
    detail += buf;
  }
  std::fprintf(g_csv,
               "%ld,%s,%d,%d,%d,%.1f,%.1f,%.2f,%.1f,%.1f,%.1f,%ld,%ld,%ld,%zu,%zu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%."
               "1f,%llu,%.1f,%llu,"
               "%d,%d,%u,%u,%d,%d,%d,"
               "%zu,%d,%lld,%lld,%lld,%d,%lld,%lld,%s\n",
               frame, why, dev_game_mode(), dev_game_submode(), dev_race_state(), pu.private_mb, pu.working_set_mb,
               pu.heap_mb, pu.heap_commit_mb, pu.vm_private_mb, pu.vm_mapped_mb, pu.vm_private_regions, pu.handles,
               pu.threads, su.contexts, su.events, (unsigned long long)rr.textures,
               (unsigned long long)rr.texture_cache, (unsigned long long)rr.efb_copies, (unsigned long long)rr.displays,
               (unsigned long long)rr.pipelines, (unsigned long long)rr.samplers, (unsigned long long)rr.pending_frees,
               (double)rr.gpu_bytes / (1024.0 * 1024.0), (unsigned long long)rr.gpu_allocations,
               (double)rr.gpu_block_bytes / (1024.0 * 1024.0), (unsigned long long)rr.gpu_blocks, au.voices_acquired,
               au.voices_running, au.aram_bytes / 1024, au.aram_blocks, cu.adx_players, cu.adx_open, cu.adx_playing,
               cu.adx_buffered / 1024, cu.movie_players, (long long)res_free / 1024, (long long)res_largest / 1024,
               (long long)res_cells, n, (long long)other_free / 1024, (long long)other_cells, detail.c_str());
  std::fflush(g_csv);
}

}  // namespace

bool mem_log_open(const std::string& path, long every) {
  g_csv = std::fopen(path.c_str(), "w");
  if (!g_csv) return false;
  g_every = every > 0 ? every : 600;
  g_path = path;
  if (const char* h = std::getenv("FZGX_HEAP_HISTO")) {
    for (const char* q = h; *q;) {
      char* end = nullptr;
      const long f = std::strtol(q, &end, 10);
      if (end == q) break;
      g_histo_frames.insert(f);
      q = *end ? end + 1 : end;
    }
  }
  std::fprintf(g_csv,
               "frame,why,mode,submode,race_state,private_mb,working_set_mb,heap_mb,heap_commit_mb,vm_private_mb,vm_"
               "mapped_mb,vm_regions,handles,threads,contexts,events,textures,"
               "texture_cache,efb_copies,displays,pipelines,samplers,pending_frees,gpu_mb,gpu_allocations,gpu_block_mb,"
               "gpu_blocks,"
               "voices,"
               "voices_running,aram_kb,aram_blocks,adx_players,adx_open,adx_playing,adx_buffer_kb,movie_players,"
               "resident_free_kb,resident_largest_kb,resident_cells,heaps,scene_free_kb,scene_cells,heap_detail\n");
  return true;
}

void mem_log_frame(long frame) {
  if (!g_csv) return;
  const int32_t mode = dev_game_mode(), submode = dev_game_submode(), race = dev_race_state();
  const bool changed = mode != g_last_mode || submode != g_last_submode || race != g_last_race;
  g_last_mode = mode, g_last_submode = submode, g_last_race = race;
  if (changed)
    write_line(frame, "scene");
  else if (frame % g_every == 0)
    write_line(frame, "tick");
  if (g_histo_frames.count(frame)) write_heap_histogram(frame);
}

void mem_log_close() {
  if (g_csv) std::fclose(g_csv), g_csv = nullptr;
}

}  // namespace fzgx::app
