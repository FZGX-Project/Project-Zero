// DVD layer test against a real data folder (FZGX_DATA=<extracted folder>); skipped without one.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dolphin/dvd.h"
#include "dolphin/os.h"
#include "extract.h"
#include "port.h"
#include "sha1.h"

static int failures = 0;
#define CHECK(cond)                                                                    \
  do {                                                                                 \
    if (!(cond)) {                                                                     \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);    \
      failures++;                                                                      \
    }                                                                                  \
  } while (0)

int main() {
  const char* data = std::getenv("FZGX_DATA");
  if (!data || !fzgx::data_folder_is_valid(data)) {
    std::printf("FZGX_DATA not set to a data folder: test skipped\n");
    return 0;
  }
  fzgx::port::InitOptions opt;
  opt.data_dir = data;
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  fzgx::port::init(opt);
  DVDInit();

  CHECK(std::memcmp(DVDGetCurrentDiskID()->gameName, "GFZE", 4) == 0);

  DVDFileInfo fi;
  CHECK(DVDOpen("/fze.str", &fi));
  const s32 entry = DVDConvertPathToEntrynum("fze.str");
  CHECK(entry > 0);
  std::vector<char> buf((fi.length + 31) & ~31u);
  CHECK(DVDReadPrio(&fi, buf.data(), static_cast<s32>(buf.size()), 0, 2) == static_cast<s32>(buf.size()));
  DVDClose(&fi);

  // Relative paths after DVDChangeDir, case-insensitive like the console.
  CHECK(DVDChangeDir("/enemy_line"));
  CHECK(DVDOpen("LINE__.BIN", &fi));
  CHECK(fi.length > 1000000);
  CHECK(DVDChangeDir("/"));

  // Async read completes at a safe point and calls back.
  static int called = 0;
  static s32 result = 0;
  std::vector<char> head(32);
  CHECK(DVDReadAsyncPrio(&fi, head.data(), 32, 0,
                         [](s32 r, DVDFileInfo*) {
                           called++;
                           result = r;
                         },
                         2));
  CHECK(called == 0);
  while (DVDGetCommandBlockStatus(&fi.cb) != DVD_STATE_END) {
  }
  CHECK(called == 1 && result == 32);
  CHECK(!DVDOpen("/does/not/exist.bin", &fi));

  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all dvd tests passed\n");
  return 0;
}
