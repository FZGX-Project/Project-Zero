// Memory-card tests in a temporary save folder: mount/format/check, create/write/read/status/
// attributes/rename/delete round trips, persistence across a restart, the GCI layout on disk,
// result codes (BUSY rule, access rules, limits), crash leftovers, damaged files, encodings, slots;
// backups and recovery (rotation, identical content, restore, all backups damaged, interrupted saves, crash mark);
// damaged-save notices and restoring a backup by choice (card/notice.h, answered by a script instead of dialogs).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "card/card_internal.h"
#include "card/notice.h"
#include "card/storage.h"
#include "dolphin/card.h"
#include "dolphin/dvd.h"
#include "port.h"

using namespace fzgx::port;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

static int g_cb_calls = 0;
static s32 g_cb_result = 99;
static s32 g_cb_chan = -9;
static void callback(s32 chan, s32 result) {
  g_cb_calls++;
  g_cb_result = result;
  g_cb_chan = chan;
}
static int g_detach_calls = 0;
static s32 g_detach_result = 99;
static void detach(s32, s32 result) {
  g_detach_calls++;
  g_detach_result = result;
}

static DVDDiskID g_id;

static void restart() {  // like quitting and starting the game again
  card::shutdown();
  CARDInit();
  CARDSetDiskID(0, &g_id);
  CARDSetDiskID(1, &g_id);
}

static std::vector<uint8_t> file_bytes(const fs::path& p) {
  std::vector<uint8_t> b;
  storage::read_all(p, b);
  return b;
}

// ---- backups: a stand-in for the game's check (src/app/save_check.c): files named "*.dat" carry a 16-bit sum of
// their data after the first two bytes in those two bytes (little-endian, like the port's saves; big-endian: a save
// of a GameCube or Dolphin); other files are not checked.
static uint16_t data_sum(const uint8_t* data, size_t size) {
  uint32_t sum = 0x5A5A;  // (all-zero data does not pass, as with the game's CRC)
  for (size_t i = 2; i < size; i++) sum += data[i];
  return static_cast<uint16_t>(sum);
}
static card::SaveCheck fake_check(const card::DirEntry& e, const uint8_t* data, size_t size) {
  size_t n = 0;
  while (n < CARD_FILENAME_MAX && e.fileName[n]) n++;
  if (n < 4 || std::memcmp(e.fileName + n - 4, ".dat", 4) != 0) return card::SaveCheck::kUnknown;
  if (size < 2) return card::SaveCheck::kDamaged;
  const uint16_t sum = data_sum(data, size);
  if (static_cast<uint16_t>(data[0] | (data[1] << 8)) == sum) return card::SaveCheck::kValid;
  return static_cast<uint16_t>((data[0] << 8) | data[1]) == sum ? card::SaveCheck::kConsoleFile
                                                                 : card::SaveCheck::kDamaged;
}
// Save data number `n` (2 blocks) with a valid sum.
static std::vector<uint8_t> save_version(int n) {
  std::vector<uint8_t> d(2 * 8192);
  for (size_t i = 2; i < d.size(); i++) d[i] = static_cast<uint8_t>(n * 31 + i * 7);
  const uint16_t sum = data_sum(d.data(), d.size());
  d[0] = static_cast<uint8_t>(sum);
  d[1] = static_cast<uint8_t>(sum >> 8);
  return d;
}
// The version files of a file in a backup store, oldest first.
static std::vector<fs::path> versions_of(const fs::path& folder) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (const fs::directory_entry& de : fs::directory_iterator(folder, ec)) out.push_back(de.path());
  std::sort(out.begin(), out.end());
  return out;
}
static std::vector<uint8_t> data_of(const fs::path& gci) {  // the data of a .gci file (without the entry)
  std::vector<uint8_t> b = file_bytes(gci);
  return b.size() > 64 ? std::vector<uint8_t>(b.begin() + 64, b.end()) : std::vector<uint8_t>();
}
static void flip_byte(const fs::path& p, size_t offset) {
  std::vector<uint8_t> b = file_bytes(p);
  if (offset < b.size()) b[offset] ^= 0x55;
  storage::write_atomic(p, b.data(), b.size());
}

// ---- notices: the player's answers come from a script. Each answer is the start of a button label ("" = the
// cancel button, also when the script has run out); every message is recorded.
struct ScriptUi : card::notice::Ui {
  std::vector<std::string> answers;
  size_t next = 0;
  std::vector<std::string> titles, texts, opened;
  std::vector<std::vector<std::string>> buttons;
  int ask(Kind, const std::string& title, const std::string& text, const std::vector<std::string>& b, int,
          int cancel_button) override {
    titles.push_back(title);
    texts.push_back(text);
    buttons.push_back(b);
    if (next >= answers.size()) return cancel_button;
    const std::string a = answers[next++];
    for (size_t i = 0; i < b.size() && !a.empty(); i++)
      if (b[i].rfind(a, 0) == 0) return static_cast<int>(i);
    return cancel_button;
  }
  void open_folder(const std::string& path) override { opened.push_back(path); }
  void reset(std::vector<std::string> a) {
    *this = ScriptUi{};
    answers = std::move(a);
  }
  bool said(const std::string& part) const {
    for (const std::string& t : texts)
      if (t.find(part) != std::string::npos) return true;
    return false;
  }
};
static ScriptUi g_ui;
static int g_hook_calls = 0;
static void notice_hook() {  // what the app does inside a mount
  g_hook_calls++;
  card::notice::show_recovery_events(g_ui);
}
// The game's words for the test saves (the app's describer: src/app/save_check.c).
static std::string fake_describe(const card::DirEntry& e, const uint8_t*, size_t) {
  return std::strncmp(e.fileName, "save.dat", CARD_FILENAME_MAX) == 0 ? "the test save" : "";
}

int main() {
  const fs::path dir = fs::temp_directory_path() / "fzgx_test_card";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path card_a = dir / "card_a";

  InitOptions opt;
  opt.save_dir = storage::to_utf8(dir);
  opt.virtual_time = true;
  opt.headless = true;
  opt.arena_size = 1u << 20;
  init(opt);

  std::memset(&g_id, 0, sizeof g_id);
  std::memcpy(g_id.gameName, "GFZE", 4);
  std::memcpy(g_id.company, "8P", 2);

  CHECK(CARDGetResultCode(0) == CARD_RESULT_FATAL_ERROR);  // before CARDInit
  CARDInit();
  CHECK(fs::exists(dir / "memcard.ini"));
  CHECK(CARDSetDiskID(0, &g_id) == CARD_RESULT_READY && CARDSetDiskID(1, &g_id) == CARD_RESULT_READY);
  CHECK(std::memcmp(CARDGetDiskID(0)->company, "8P", 2) == 0 &&
        std::memcmp(CARDGetDiskID(1)->gameName, "GFZE", 4) == 0);
  CHECK(CARDSetDiskID(2, &g_id) == CARD_RESULT_FATAL_ERROR && CARDGetDiskID(2) == nullptr);

  // ---- probe and mount -------------------------------------------------------------------------
  s32 mem = 0, sec = 0, bytes = 0, files = 0;
  CHECK(CARDProbeEx(0, &mem, &sec) == CARD_RESULT_READY && mem == CARD_SIZE_MBIT_16 && sec == CARD_SECTOR_SIZE);
  CHECK(CARDProbeEx(2, &mem, &sec) == CARD_RESULT_FATAL_ERROR);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_NOCARD);
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_NOCARD);  // not mounted
  CHECK(CARDUnmount(0) == CARD_RESULT_NOCARD);

  static uint8_t work_area[CARD_WORKAREA_SIZE];
  CHECK(CARDMountAsync(0, work_area, detach, nullptr) == CARD_RESULT_READY);
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_BUSY);  // one operation at a time
  CHECK(CARDMountAsync(0, work_area, detach, nullptr) == CARD_RESULT_BUSY);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY);  // completes at this safe point
  CHECK(fs::exists(card_a / "card.ini"));
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_READY && bytes == 251 * 8192 && files == 127);
  u64 serial = 0;
  CHECK(CARDGetSerialNo(0, &serial) == CARD_RESULT_READY && serial != 0);

  // ---- create -----------------------------------------------------------------------------------
  CARDFileInfo fi{}, fi2{};
  g_cb_calls = 0;
  const s32 x_create = CARDGetXferredBytes(0);
  CHECK(CARDCreateAsync(0, "f_zero_gx_test", 3 * 8192, &fi, callback) == CARD_RESULT_READY);
  CHECK(g_cb_calls == 0);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY && g_cb_calls == 1 && g_cb_result == CARD_RESULT_READY &&
        g_cb_chan == 0);
  CHECK(CARDGetXferredBytes(0) - x_create == 2 * 8192);
  CHECK(fi.chan == 0 && fi.fileNo == 0 && fi.iBlock == 5);
  const fs::path gci = card_a / "8P-GFZE-f_zero_gx_test.gci";
  CHECK(fs::exists(gci) && fs::file_size(gci) == 64 + 3 * 8192);
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_READY && bytes == 248 * 8192 && files == 126);
  CHECK(CARDCreate(0, "f_zero_gx_test", 8192, &fi2) == CARD_RESULT_EXIST);
  CHECK(CARDCreate(0, "abcdefghijklmnopqrstuvwxyz0123456", 8192, &fi2) == CARD_RESULT_NAMETOOLONG);  // 33
  CHECK(CARDCreate(0, "odd_size", 100, &fi2) == CARD_RESULT_FATAL_ERROR);
  CHECK(CARDCreate(0, "too_big", 249 * 8192, &fi2) == CARD_RESULT_INSSPACE);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_INSSPACE);  // a synchronous call leaves its result

  // ---- write / read -----------------------------------------------------------------------------
  std::vector<uint8_t> data(3 * 8192);
  for (size_t i = 0; i < data.size(); i++) data[i] = static_cast<uint8_t>(i * 7 + 3);
  const s32 x0 = CARDGetXferredBytes(0);
  CHECK(CARDWrite(&fi, data.data(), 3 * 8192, 0) == CARD_RESULT_READY);
  CHECK(CARDGetXferredBytes(0) - x0 == 4 * 8192);                         // data + directory: the game's progress bar
  CHECK(CARDWrite(&fi, data.data(), 512, 0) == CARD_RESULT_FATAL_ERROR);  // whole blocks only
  CHECK(CARDWrite(&fi, data.data(), 8192, 3 * 8192) == CARD_RESULT_LIMIT);
  CHECK(CARDWriteAsync(&fi, data.data() + 8192, 8192, 8192, callback) == CARD_RESULT_READY);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY && g_cb_result == CARD_RESULT_READY);
  std::vector<uint8_t> back(1024);
  CHECK(CARDRead(&fi, back.data(), 1024, 8192 + 512) == CARD_RESULT_READY);
  CHECK(std::memcmp(back.data(), data.data() + 8192 + 512, 1024) == 0);
  CHECK(CARDRead(&fi, back.data(), 100, 0) == CARD_RESULT_FATAL_ERROR);  // 512-byte units
  CHECK(CARDRead(&fi, back.data(), 1024, 3 * 8192 - 512) == CARD_RESULT_LIMIT);
  g_cb_calls = 0;
  CHECK(CARDReadAsync(&fi, back.data(), 512, 0, callback) == CARD_RESULT_READY);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY && g_cb_calls == 1 && back[0] == data[0]);

  // ---- status and attributes ---------------------------------------------------------------------
  CARDStat st{};
  CHECK(CARDGetStatus(0, fi.fileNo, &st) == CARD_RESULT_READY);
  CHECK(std::strcmp(st.fileName, "f_zero_gx_test") == 0 && st.length == 3 * 8192);
  CHECK(std::memcmp(st.gameName, "GFZE", 4) == 0 && std::memcmp(st.company, "8P", 2) == 0);
  CHECK(st.iconAddr == 0xFFFFFFFFu && st.commentAddr == 0xFFFFFFFFu && st.offsetData == 0 &&
        st.offsetBanner == 0xFFFFFFFFu && CARDGetIconSpeed(&st, 0) == CARD_STAT_SPEED_FAST);
  CARDSetBannerFormat(&st, CARD_STAT_BANNER_RGB5A3);
  CARDSetIconAddress(&st, 0);
  CARDSetIconFormat(&st, 0, CARD_STAT_ICON_C8);
  CARDSetIconFormat(&st, 1, CARD_STAT_ICON_RGB5A3);
  CARDSetIconSpeed(&st, 0, CARD_STAT_SPEED_SLOW);
  CARDSetIconSpeed(&st, 1, CARD_STAT_SPEED_SLOW);
  CARDSetIconSpeed(&st, 2, CARD_STAT_SPEED_END);
  CARDSetCommentAddress(&st, 9728 + 0x40);
  CARDStat bad = st;
  bad.iconAddr = 512;
  CHECK(CARDSetStatus(0, fi.fileNo, &bad) == CARD_RESULT_FATAL_ERROR);
  bad = st;
  bad.commentAddr = 8192 - 32;  // the 64-byte comment would cross a block
  CHECK(CARDSetStatus(0, fi.fileNo, &bad) == CARD_RESULT_FATAL_ERROR);
  CHECK(CARDSetStatus(0, fi.fileNo, &st) == CARD_RESULT_READY);
  // banner RGB5A3 (6144 bytes) at 0, icon 0 C8 (1024), icon 1 RGB5A3 (2048), shared C8 palette (512)
  CHECK(st.offsetBanner == 0 && st.offsetBannerTlut == 0xFFFFFFFFu && st.offsetIcon[0] == 6144 &&
        st.offsetIcon[1] == 7168 && st.offsetIcon[2] == 0xFFFFFFFFu && st.offsetIconTlut == 9216 &&
        st.offsetData == 9728);
  CARDStat st2{};
  CHECK(CARDGetStatus(0, fi.fileNo, &st2) == CARD_RESULT_READY);
  CHECK(st2.bannerFormat == st.bannerFormat && st2.iconFormat == st.iconFormat && st2.iconSpeed == st.iconSpeed &&
        st2.commentAddr == st.commentAddr && st2.offsetData == 9728 && st2.offsetIcon[1] == 7168);
  CHECK(CARDSetAttributes(0, fi.fileNo, CARD_ATTR_PUBLIC | CARD_ATTR_NO_COPY | CARD_ATTR_NO_MOVE) == CARD_RESULT_READY);
  u8 attr = 0;
  CHECK(CARDGetAttributes(0, fi.fileNo, &attr) == CARD_RESULT_READY && attr == 0x1C);
  CHECK(CARDSetAttributesAsync(0, fi.fileNo, 0x1C, callback) == CARD_RESULT_READY);  // unchanged: no write
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY);

  // ---- the GCI file on disk ------------------------------------------------------------------------
  {
    const std::vector<uint8_t> b = file_bytes(gci);
    CHECK(b.size() == 64 + 3 * 8192);
    if (b.size() == 64 + 3 * 8192) {
      CHECK(std::memcmp(&b[0], "GFZE8P", 6) == 0 && b[6] == 0xFF && b[7] == CARD_STAT_BANNER_RGB5A3);
      CHECK(std::strcmp(reinterpret_cast<const char*>(&b[8]), "f_zero_gx_test") == 0);
      CHECK(b[0x2C] == 0 && b[0x2F] == 0 && b[0x34] == 0x1C && b[0x36] == 0 && b[0x37] == 5);  // iconAddr, perm, start
      CHECK(b[0x38] == 0 && b[0x39] == 3 && b[0x3A] == 0xFF && b[0x3B] == 0xFF);               // length, padding
      CHECK(b[0x3E] == ((9728 + 0x40) >> 8) && b[0x3F] == ((9728 + 0x40) & 0xFF));             // comment address
      CHECK(std::memcmp(&b[64], data.data(), data.size()) == 0);
      const card::DirEntry e = card::decode_header(b.data());
      uint8_t again[64];
      card::encode_header(e, again);
      CHECK(std::memcmp(again, b.data(), 64) == 0);
    }
  }

  // ---- access rules (another game's disk ID) ----------------------------------------------------------
  {
    DVDDiskID other = g_id;
    std::memcpy(other.gameName, "GXXE", 4);
    CHECK(CARDSetDiskID(0, &other) == CARD_RESULT_READY);
    CARDFileInfo fo{};
    fo.chan = 5;
    CHECK(CARDOpen(0, "f_zero_gx_test", &fo) == CARD_RESULT_NOFILE && fo.chan == -1);
    CHECK(CARDGetStatus(0, 0, &st2) == CARD_RESULT_READY);  // PUBLIC: readable
    CHECK(CARDFastOpen(0, 0, &fo) == CARD_RESULT_READY && fo.fileNo == 0);
    CHECK(CARDWrite(&fo, data.data(), 8192, 0) == CARD_RESULT_NOPERM);
    CHECK(CARDFastDelete(0, 0) == CARD_RESULT_NOPERM);
    CHECK(CARDSetAttributes(0, 0, 0) == CARD_RESULT_NOPERM);
    CHECK(CARDSetDiskID(0, nullptr) == CARD_RESULT_READY);  // back to the boot disk's ID
    CHECK(CARDSetDiskID(0, &g_id) == CARD_RESULT_READY);
  }
  CHECK(CARDGetStatus(0, 5, &st2) == CARD_RESULT_NOFILE);
  CHECK(CARDGetStatus(0, 127, &st2) == CARD_RESULT_FATAL_ERROR);
  CHECK(CARDClose(&fi) == CARD_RESULT_READY && fi.chan == -1);
  CHECK(CARDRead(&fi, back.data(), 512, 0) == CARD_RESULT_FATAL_ERROR);  // closed

  // ---- persistence across a restart -----------------------------------------------------------------
  CHECK(CARDUnmount(0) == CARD_RESULT_READY && CARDGetResultCode(0) == CARD_RESULT_NOCARD);
  restart();
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
  u64 serial2 = 0;
  CHECK(CARDGetSerialNo(0, &serial2) == CARD_RESULT_READY && serial2 == serial);
  CHECK(CARDOpen(0, "f_zero_gx_test", &fi) == CARD_RESULT_READY && fi.fileNo == 0 && fi.chan == 0);
  std::vector<uint8_t> all(3 * 8192);
  CHECK(CARDRead(&fi, all.data(), 3 * 8192, 0) == CARD_RESULT_READY && all == data);
  CHECK(CARDGetAttributes(0, 0, &attr) == CARD_RESULT_READY && attr == 0x1C);
  CHECK(CARDGetStatus(0, 0, &st2) == CARD_RESULT_READY && st2.offsetData == 9728);

  // Directory slots are kept: a file created in slot 1 stays there after slot 0 is deleted.
  CHECK(CARDCreate(0, "second", 8192, &fi2) == CARD_RESULT_READY && fi2.fileNo == 1 && fi2.iBlock == 8);
  CHECK(CARDFastDelete(0, 0) == CARD_RESULT_READY && !fs::exists(gci));
  CHECK(CARDOpen(0, "f_zero_gx_test", &fi) == CARD_RESULT_NOFILE);
  CHECK(CARDUnmount(0) == CARD_RESULT_READY);
  restart();
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
  CHECK(CARDOpen(0, "second", &fi2) == CARD_RESULT_READY && fi2.fileNo == 1);

  // ---- rename and delete --------------------------------------------------------------------------------
  CHECK(CARDRename(0, "second", "renamed") == CARD_RESULT_READY);
  CHECK(CARDOpen(0, "second", &fi2) == CARD_RESULT_NOFILE && CARDOpen(0, "renamed", &fi2) == CARD_RESULT_READY);
  CHECK(fi2.fileNo == 1 && fs::exists(card_a / "8P-GFZE-renamed.gci") && !fs::exists(card_a / "8P-GFZE-second.gci"));
  CHECK(CARDRename(0, "nothere", "x") == CARD_RESULT_NOFILE);
  CHECK(CARDRename(0, "renamed", "abcdefghijklmnopqrstuvwxyz0123456") == CARD_RESULT_NAMETOOLONG);
  CHECK(CARDCreate(0, "third", 2 * 8192, &fi) == CARD_RESULT_READY && fi.fileNo == 0);
  CHECK(CARDRename(0, "third", "renamed") == CARD_RESULT_EXIST);
  CHECK(CARDRenameAsync(0, "third", "fourth", callback) == CARD_RESULT_READY);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY && fs::exists(card_a / "8P-GFZE-fourth.gci"));
  CHECK(CARDDelete(0, "renamed") == CARD_RESULT_READY);
  CHECK(CARDDelete(0, "renamed") == CARD_RESULT_NOFILE);
  g_cb_calls = 0;
  CHECK(CARDDeleteAsync(0, "fourth", callback) == CARD_RESULT_READY);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY && g_cb_calls == 1);
  CHECK(CARDFastDeleteAsync(0, 0, callback) == CARD_RESULT_NOFILE);  // checked before starting
  CHECK(CARDGetResultCode(0) == CARD_RESULT_NOFILE);
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_READY && bytes == 251 * 8192 && files == 127);

  // ---- crash leftovers, damaged and imported files ---------------------------------------------------------
  CHECK(CARDUnmount(0) == CARD_RESULT_READY);
  CHECK(storage::write_atomic(card_a / "8P-GFZE-x.gci.tmp", std::string("interrupted write")));
  CHECK(storage::write_atomic(card_a / "junk.gci", std::string(100, 'j')));
  {
    card::DirEntry e;
    std::memcpy(e.gameName, "GFZE", 4);
    std::memcpy(e.company, "8P", 2);
    std::strcpy(e.fileName, "imported");
    e.length = 1;
    e.startBlock = 40;
    std::vector<uint8_t> b(64 + 8192, 0x5A);
    card::encode_header(e, b.data());
    CHECK(storage::write_atomic(card_a / "from_another_tool.gci", b.data(), b.size()));
  }
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_BROKEN);
  CHECK(!fs::exists(card_a / "8P-GFZE-x.gci.tmp"));
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_BROKEN);
  CHECK(CARDOpen(0, "imported", &fi) == CARD_RESULT_BROKEN);
  s32 xfer = -1;
  CHECK(CARDCheckEx(0, &xfer) == CARD_RESULT_READY && xfer > 0);
  CHECK(fs::exists(card_a / "junk.gci.bad") && !fs::exists(card_a / "junk.gci"));
  CHECK(CARDOpen(0, "imported", &fi) == CARD_RESULT_READY && fi.iBlock == 40);
  CHECK(CARDRead(&fi, back.data(), 512, 0) == CARD_RESULT_READY && back[0] == 0x5A && back[511] == 0x5A);
  CHECK(CARDCheck(0) == CARD_RESULT_READY);
  CHECK(CARDCheckAsync(0, callback) == CARD_RESULT_READY && CARDGetResultCode(0) == CARD_RESULT_READY);
  // A damaged card.ini without an intact backup (see "backups" below): BROKEN, repaired by CARDCheck; the saves
  // survive.
  CHECK(CARDUnmount(0) == CARD_RESULT_READY);
  CHECK(fs::exists(dir / "backups" / "card_a" / "card.ini"));  // card.ini had earlier versions
  fs::remove_all(dir / "backups" / "card_a" / "card.ini", ec);
  restart();
  CHECK(storage::write_atomic(card_a / "card.ini", std::string("serial = nonsense\n")));
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_BROKEN);
  CHECK(CARDCheck(0) == CARD_RESULT_READY);
  CHECK(CARDOpen(0, "imported", &fi) == CARD_RESULT_READY);
  CHECK(CARDUnmount(0) == CARD_RESULT_READY);
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);

  // ---- font encoding -------------------------------------------------------------------------------------------
  CHECK(__CARDGetFontEncode() == CARD_ENCODE_ANSI);
  CHECK(__CARDSetFontEncode(5) == CARD_ENCODE_ANSI && __CARDGetFontEncode() == CARD_ENCODE_ANSI);
  CHECK(__CARDSetFontEncode(CARD_ENCODE_SJIS) == CARD_ENCODE_ANSI);
  CHECK(CARDUnmount(0) == CARD_RESULT_READY);
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_ENCODING);
  CHECK(CARDCheck(0) == CARD_RESULT_ENCODING);
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_BROKEN);
  const s32 x_format = CARDGetXferredBytes(0);
  CHECK(CARDFormat(0) == CARD_RESULT_READY);
  CHECK(CARDGetXferredBytes(0) - x_format == 5 * 8192);
  CHECK(!fs::exists(card_a / "from_another_tool.gci") && fs::exists(card_a / "junk.gci.bad"));
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_READY && bytes == 251 * 8192 && files == 127);
  CHECK(CARDGetSerialNo(0, &serial2) == CARD_RESULT_READY && serial2 != serial);
  CHECK(__CARDSetFontEncode(CARD_ENCODE_ANSI) == CARD_ENCODE_SJIS);
  CHECK(CARDUnmount(0) == CARD_RESULT_READY);
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_ENCODING);
  g_cb_calls = 0;
  CHECK(CARDFormatAsync(0, callback) == CARD_RESULT_READY);
  CHECK(CARDGetResultCode(0) == CARD_RESULT_READY && g_cb_calls == 1);

  // ---- slot B, card removal, other card sizes ------------------------------------------------------------------
  g_cb_calls = 0;
  CHECK(CARDMountAsync(1, work_area, detach, callback) == CARD_RESULT_READY);
  CHECK(CARDGetResultCode(1) == CARD_RESULT_READY && g_cb_calls == 1 && g_cb_chan == 1);
  CHECK(fs::exists(dir / "card_b" / "card.ini"));
  CHECK(card::slot_folder(1) == storage::to_utf8(dir / "card_b"));
  g_detach_calls = 0;
  card::set_slot_folder(1, "none");  // pull the card out
  CHECK(card::slot_folder(1).empty());
  CHECK(CARDGetResultCode(1) == CARD_RESULT_NOCARD && g_detach_calls == 1 && g_detach_result == CARD_RESULT_NOCARD);
  CHECK(CARDProbeEx(1, &mem, &sec) == CARD_RESULT_NOCARD);
  CHECK(CARDMountAsync(1, work_area, detach, callback) == CARD_RESULT_NOCARD &&
        CARDGetResultCode(1) == CARD_RESULT_NOCARD);
  // An operation in flight when the card is pulled completes with NOCARD.
  g_cb_calls = 0;
  CHECK(CARDCreateAsync(0, "in_flight", 8192, &fi, callback) == CARD_RESULT_READY);
  card::set_slot_folder(0, "card_a");  // pulled and re-inserted before the completion
  CHECK(CARDGetResultCode(0) == CARD_RESULT_NOCARD && g_cb_calls == 1 && g_cb_result == CARD_RESULT_NOCARD);
  CHECK(CARDFreeBlocks(0, &bytes, &files) == CARD_RESULT_NOCARD);
  // memcard.ini: another folder in slot B and the size of new cards.
  CHECK(storage::write_atomic(dir / "memcard.ini",
                              std::string("slot_a = card_a\nslot_b = small card\nnew_card_size_mbit = 4\n")));
  restart();
  CHECK(CARDProbeEx(1, &mem, &sec) == CARD_RESULT_READY && mem == 4);
  CHECK(CARDProbeEx(0, &mem, &sec) == CARD_RESULT_READY && mem == 16);  // existing card keeps its size
  CHECK(CARDMount(1, work_area, detach) == CARD_RESULT_READY);
  CHECK(CARDFreeBlocks(1, &bytes, &files) == CARD_RESULT_READY && bytes == 59 * 8192);
  CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
  CHECK(CARDOpen(0, "in_flight", &fi) == CARD_RESULT_READY);  // its I/O had happened before the pull
  CHECK(card::user_blocks(CARD_SIZE_MBIT_128) == 2043 && card::user_blocks(CARD_SIZE_MBIT_64) == 1019);
  // Host names of unusual file names stay valid and unique.
  {
    card::DirEntry e;
    std::memcpy(e.gameName, "GFZE", 4);
    std::memcpy(e.company, "8P", 2);
    std::strcpy(e.fileName, "a/b:c*?");
    CHECK(card::host_file_name(e) == "8P-GFZE-a_b_c__.gci");
    CHECK(CARDCreate(0, "a/b:c*?", 8192, &fi) == CARD_RESULT_READY);
    CHECK(CARDCreate(0, "a_b_c__", 8192, &fi2) == CARD_RESULT_READY);
    CHECK(fs::exists(card_a / "8P-GFZE-a_b_c__.gci") && fs::exists(card_a / "8P-GFZE-a_b_c__~2.gci"));
  }
  // Deferred durability (real-time play): writes return at once and land in order; reads and direct folder
  // operations wait for them; no temporary file remains.
  {
    storage::set_deferred_durability(true);
    const fs::path f = dir / "deferred.bin";
    for (int i = 0; i < 20; i++) CHECK(storage::write_atomic(f, std::string(1000 + i, (char)('a' + i))));
    const std::vector<uint8_t> last = file_bytes(f);  // read_all waits for the queue
    CHECK(last.size() == 1019 && last[0] == 'a' + 19);
    CHECK(CARDCreate(0, "deferred", 8192, &fi) == CARD_RESULT_READY);
    CHECK(CARDDelete(0, "deferred") == CARD_RESULT_READY);  // the queued creation must not bring the file back
    storage::set_deferred_durability(false);                // waits for the queue
    CHECK(!fs::exists(card_a / "8P-GFZE-deferred.gci"));
    int tmps = 0;
    for (const fs::path& d : {dir, card_a})
      for (const fs::directory_entry& de : fs::directory_iterator(d)) tmps += de.path().extension() == ".tmp";
    CHECK(tmps == 0);
  }

  // ---- backups, damage checks, crash recovery -----------------------------------------------------------------
  {
    CHECK(storage::write_atomic(dir / "memcard.ini", std::string("slot_a = bk\nslot_b = none\n")));  // default: 3
    restart();
    card::set_save_check(fake_check);
    const fs::path bk = dir / "bk", store = dir / "backups" / "bk";
    const std::string host = "8P-GFZE-save.dat.gci";
    const fs::path live = bk / host, versions = store / host;
    CARDFileInfo f{};
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(CARDCreate(0, "save.dat", 2 * 8192, &f) == CARD_RESULT_READY);
    // Rotation: every write that changes the data keeps the version it replaces, the last 3 by default. The first
    // write replaces a file that was created but never written: no save yet, no version.
    for (int n = 1; n <= 6; n++) CHECK(CARDWrite(&f, save_version(n).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    std::vector<fs::path> v = versions_of(versions);
    CHECK(v.size() == 3);
    if (v.size() == 3) {
      CHECK(storage::to_utf8(v[0].filename()).rfind("000003-", 0) == 0 && v[0].extension() == ".gci");
      CHECK(data_of(v[0]) == save_version(3) && data_of(v[1]) == save_version(4) && data_of(v[2]) == save_version(5));
      CHECK(file_bytes(v[2]).size() == 64 + 2 * 8192);  // a complete .gci file
    }
    CHECK(data_of(live) == save_version(6));
    // Same content again (a time stamp or the status alone): no new version.
    CHECK(CARDWrite(&f, save_version(6).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    CARDStat st{};
    CHECK(CARDGetStatus(0, f.fileNo, &st) == CARD_RESULT_READY && CARDSetStatus(0, f.fileNo, &st) == CARD_RESULT_READY);
    CHECK(versions_of(versions) == v);
    // An older content again is not stored twice: its old version goes, the new one is the newest.
    CHECK(CARDWrite(&f, save_version(4).data(), 2 * 8192, 0) == CARD_RESULT_READY);  // keeps 6
    CHECK(CARDWrite(&f, save_version(5).data(), 2 * 8192, 0) == CARD_RESULT_READY);  // keeps 4 (was 000004-)
    v = versions_of(versions);
    CHECK(v.size() == 3);
    if (v.size() == 3) {
      CHECK(storage::to_utf8(v[0].filename()).rfind("000005-", 0) == 0 &&
            storage::to_utf8(v[2].filename()).rfind("000007-", 0) == 0);
      CHECK(data_of(v[0]) == save_version(5) && data_of(v[1]) == save_version(6) && data_of(v[2]) == save_version(4));
    }
    CHECK(fs::exists(store / "card.ini"));  // card.ini changed when the file was created
    // The backups are outside the card folder.
    int card_files = 0;
    for (const fs::directory_entry& de : fs::directory_iterator(bk)) card_files += de.is_regular_file() ? 1 : 0;
    CHECK(card_files == 2);  // card.ini + the save

    // Restore: the game's check fails -> the newest intact backup; the damaged file is kept as *.bad. The newest
    // backup itself is damaged here, so the one before it is used.
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    const size_t messages = card::recovery_messages().size();
    card::take_recovery_events();  // those of the tests above
    flip_byte(live, 64 + 100);
    flip_byte(v[2], 64 + 100);
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(data_of(live) == save_version(6));
    CHECK(fs::exists(bk / (host + ".bad")) && data_of(bk / (host + ".bad")) != save_version(5));
    CHECK(card::recovery_messages().size() == messages + 1 &&
          card::recovery_messages().back().find("000006-") != std::string::npos);
    {  // the event for the player's notice
      const std::vector<card::RecoveryEvent> ev = card::take_recovery_events();
      CHECK(ev.size() == 1);
      if (ev.size() == 1) {
        CHECK(ev[0].kind == card::RecoveryEvent::Kind::kRestored && ev[0].file == host && ev[0].slot == 0 &&
              !ev[0].at_start && !ev[0].card_broken);
        CHECK(fs::path(storage::from_utf8(ev[0].kept_as)) == bk / (host + ".bad"));
        CHECK(storage::to_utf8(fs::path(storage::from_utf8(ev[0].backup)).filename()).rfind("000006-", 0) == 0);
        CHECK(ev[0].backup_time != 0 && fs::path(storage::from_utf8(ev[0].backup_dir)) == store);
      }
      CHECK(card::take_recovery_events().empty());
    }
    CHECK(fs::exists(dir / "backups" / "recovery.log"));
    CHECK(CARDOpen(0, "save.dat", &f) == CARD_RESULT_READY);
    std::vector<uint8_t> got(2 * 8192);
    CHECK(CARDRead(&f, got.data(), 2 * 8192, 0) == CARD_RESULT_READY && got == save_version(6));
    // A truncated file: restored as well (the card is READY instead of BROKEN).
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    {
      std::vector<uint8_t> b = file_bytes(live);
      b.resize(5000);
      CHECK(storage::write_atomic(live, b.data(), b.size()));
    }
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(data_of(live) == save_version(6) && fs::exists(bk / (host + ".bad2")));
    // A damaged card.ini: restored from its backup, the card keeps its serial number.
    u64 serial_bk = 0, serial_after = 0;
    CHECK(CARDGetSerialNo(0, &serial_bk) == CARD_RESULT_READY);
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    CHECK(storage::write_atomic(bk / "card.ini", std::string("serial = nonsense\n")));
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(CARDGetSerialNo(0, &serial_after) == CARD_RESULT_READY && serial_after == serial_bk);
    CHECK(fs::exists(bk / "card.ini.bad"));

    // All backups damaged: as before. A file the game's check rejects stays (the game reports it), a truncated one
    // makes the card BROKEN until CARDCheck moves it aside.
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    for (const fs::path& p : versions_of(versions)) flip_byte(p, 64 + 7);
    flip_byte(live, 64 + 7);
    const std::vector<uint8_t> damaged = file_bytes(live);
    card::take_recovery_events();
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    // ... it stays for the game to report, and a copy is kept aside (the game offers to delete it)
    CHECK(file_bytes(live) == damaged && file_bytes(bk / (host + ".bad3")) == damaged);
    {
      const std::vector<card::RecoveryEvent> ev = card::take_recovery_events();
      CHECK(ev.size() == 1 && ev[0].kind == card::RecoveryEvent::Kind::kNotRepaired && !ev[0].card_broken &&
            fs::path(storage::from_utf8(ev[0].kept_as)) == bk / (host + ".bad3"));
    }
    // Reported once per run and content: the next mount makes no second copy, message or event.
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(!fs::exists(bk / (host + ".bad4")) && card::recovery_messages().size() == messages + 4 &&
          card::take_recovery_events().empty());
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    {
      std::vector<uint8_t> b = damaged;
      b.resize(100);
      CHECK(storage::write_atomic(live, b.data(), b.size()));
    }
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_BROKEN);
    {  // the notice names the place CARDCheck moves it to
      const std::vector<card::RecoveryEvent> ev = card::take_recovery_events();
      CHECK(ev.size() == 1 && ev[0].kind == card::RecoveryEvent::Kind::kNotRepaired && ev[0].card_broken &&
            fs::path(storage::from_utf8(ev[0].kept_as)) == bk / (host + ".bad4"));
    }
    CHECK(CARDCheck(0) == CARD_RESULT_READY && fs::exists(bk / (host + ".bad4")) && !fs::exists(live));
    CHECK(card::recovery_messages().size() == messages + 5);

    // An interrupted replacement (a crash after the game was told the save is done, deferred durability): the
    // newest complete temporary file is finished, the version it replaces becomes a backup; incomplete ones go.
    CHECK(CARDCreate(0, "save.dat", 2 * 8192, &f) == CARD_RESULT_READY);
    CHECK(CARDWrite(&f, save_version(7).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    {
      std::vector<uint8_t> b = file_bytes(live);
      CHECK(b.size() == 64 + 2 * 8192);
      const std::vector<uint8_t> v8 = save_version(8);
      std::copy(v8.begin(), v8.end(), b.begin() + 64);
      CHECK(storage::write_atomic(bk / (host + ".12.tmp"), b.data(), b.size()));
      CHECK(storage::write_atomic(bk / (host + ".13.tmp"), b.data(), 300));  // cut off: incomplete
      CHECK(storage::write_atomic(bk / "card.ini.3.tmp", std::string("half a card.i")));
    }
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(data_of(live) == save_version(8));
    CHECK(!fs::exists(bk / (host + ".12.tmp")) && !fs::exists(bk / (host + ".13.tmp")) &&
          !fs::exists(bk / "card.ini.3.tmp"));
    v = versions_of(versions);
    CHECK(!v.empty() && data_of(v.back()) == save_version(7));

    // Deletion keeps the last version; deferred durability keeps the order (no temporary file remains).
    storage::set_deferred_durability(true);
    CHECK(CARDOpen(0, "save.dat", &f) == CARD_RESULT_READY);
    for (int n = 9; n <= 12; n++) CHECK(CARDWrite(&f, save_version(n).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    CHECK(CARDDelete(0, "save.dat") == CARD_RESULT_READY);
    storage::set_deferred_durability(false);
    v = versions_of(versions);
    CHECK(v.size() == 3 && data_of(v.back()) == save_version(12) && !fs::exists(live));
    for (const fs::path& p : v) CHECK(p.extension() == ".gci");

    // Crash detection: the mark stays while the program runs; at the next start after a crash every save is
    // checked and repaired at once, without a mount.
    CHECK(CARDCreate(0, "save.dat", 2 * 8192, &f) == CARD_RESULT_READY);
    CHECK(CARDWrite(&f, save_version(13).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    CHECK(CARDWrite(&f, save_version(14).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    const fs::path mark = dir / "session.lock";
    fs::remove(mark, ec);
    CHECK(!card::begin_session() && fs::exists(mark));
    flip_byte(live, 64 + 1000);  // ... then the program crashes (no end_session)
    card::shutdown();
    CHECK(card::begin_session());  // the next start
    CHECK(data_of(live) == save_version(13) && fs::exists(mark));
    {  // found at the start: the notice says why the saves were checked
      card::set_save_describer(fake_describe);
      g_ui.reset({"OK"});
      CHECK(card::notice::show_recovery_events(g_ui) == 1);
      CHECK(g_ui.texts.size() == 1 && g_ui.said("did not end normally") &&
            g_ui.said("The test save on memory card A") && g_ui.said("repaired automatically") && g_ui.said(".bad"));
      CHECK(!g_ui.buttons.empty() && g_ui.buttons[0].front() == "OK" && g_ui.buttons[0].back() == "Saves Folder");
      card::set_save_describer(nullptr);
    }
    CHECK(storage::holding_session_lock() && !card::session_running_elsewhere());
    card::end_session();
    CHECK(!fs::exists(mark));
    CHECK(!card::begin_session());
    card::end_session();

    // backup_count = 0: no new versions (existing ones still serve recovery).
    CHECK(storage::write_atomic(dir / "memcard.ini", std::string("slot_a = bk\nslot_b = none\nbackup_count = 0\n")));
    restart();
    const std::vector<fs::path> before = versions_of(versions);
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY && CARDOpen(0, "save.dat", &f) == CARD_RESULT_READY);
    CHECK(CARDWrite(&f, save_version(15).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    CHECK(versions_of(versions) == before);
    // Formatting keeps the last version of every save (default count again).
    CHECK(storage::write_atomic(dir / "memcard.ini", std::string("slot_a = bk\nslot_b = none\nbackup_count = 3\n")));
    restart();
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(CARDFormat(0) == CARD_RESULT_READY && !fs::exists(live));
    v = versions_of(versions);
    CHECK(!v.empty() && data_of(v.back()) == save_version(15));
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);

    // A save of a GameCube or Dolphin copied into a card folder (the game's check: SaveCheck::kConsoleFile; the game
    // cannot read it, it is imported instead): with a backup, the backup is put back and the console file kept as
    // *.bad; without one it is moved aside (renamed, not deleted), so that the game does not see it and offers no
    // deletion. The notices say so and point to the import.
    card::set_save_describer(fake_describe);
    const auto make_console = [](const fs::path& p) {  // the file's sum stored big-endian
      std::vector<uint8_t> b = file_bytes(p);
      std::swap(b[64], b[65]);
      CHECK(b[64] != b[65]);
      storage::write_atomic(p, b.data(), b.size());
    };
    for (const char* folder : {"cf", "cf2"}) {
      const bool with_backup = std::string(folder) == "cf";
      const fs::path cf = dir / folder;
      CHECK(storage::write_atomic(dir / "memcard.ini", "slot_a = " + std::string(folder) + "\nslot_b = none\n"));
      restart();
      CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
      CHECK(CARDCreate(0, "save.dat", 2 * 8192, &f) == CARD_RESULT_READY);
      CHECK(CARDWrite(&f, save_version(16).data(), 2 * 8192, 0) == CARD_RESULT_READY);  // (no version: a new file)
      if (with_backup) CHECK(CARDWrite(&f, save_version(17).data(), 2 * 8192, 0) == CARD_RESULT_READY);  // keeps 16
      CHECK(CARDUnmount(0) == CARD_RESULT_READY);
      CHECK(versions_of(dir / "backups" / folder / host).size() == (with_backup ? 1u : 0u));
      make_console(cf / host);
      const std::vector<uint8_t> console = file_bytes(cf / host);
      card::take_recovery_events();
      const size_t notes = card::recovery_messages().size();
      CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
      CHECK(file_bytes(cf / (host + ".bad")) == console);
      {
        const std::vector<std::string> m = card::recovery_messages();
        CHECK(m.size() > notes && std::any_of(m.begin() + static_cast<std::ptrdiff_t>(notes), m.end(),
                                              [](const std::string& s) {
                                                return s.find("a save of a GameCube or Dolphin") != std::string::npos;
                                              }));
      }
      g_ui.reset({"OK"});
      CHECK(card::notice::show_recovery_events(g_ui) == 1);
      CHECK(g_ui.texts.size() == 1 && g_ui.titles[0] == "Project Zero - GameCube / Dolphin save" &&
            g_ui.said("The test save on memory card A is a save of a GameCube or Dolphin") &&
            g_ui.said(".bad") && g_ui.said("\"Import .gci files...\"") && !g_ui.said("damaged") &&
            !g_ui.said("offer to delete"));
      if (with_backup) {
        CHECK(data_of(cf / host) == save_version(16) && g_ui.said("Its backup"));
      } else {
        CHECK(!fs::exists(cf / host) && g_ui.said("moved aside (not deleted)"));
        CHECK(CARDOpen(0, "save.dat", &f) == CARD_RESULT_NOFILE);  // the game does not see it
      }
      CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    }
    card::set_save_describer(nullptr);
    card::set_save_check(nullptr);
  }

  // ---- damaged-save notices and backups by choice (card/notice.h) --------------------------------------------------
  {
    CHECK(card::format_card_time(0).empty());
    CHECK(card::format_card_time(1332u * 86400 + 12 * 3600 + 5 * 60 + 59) == "2003-08-25 12:05");
    CHECK(card::format_card_time(1520u * 86400) == "2004-02-29 00:00");
    CHECK(card::format_card_time(9861u * 86400 + 23 * 3600 + 59 * 60) == "2026-12-31 23:59");
    CHECK(card::card_label(0, "x") == "memory card A" && card::card_label(1, "x") == "memory card B");

    // A path in a message box (box_path, box_text): inside the save folder from the save folder's own name on; the
    // folder itself, a path outside it and a sentence unchanged.
    {
      using card::notice::box_path;
      using card::notice::box_text;
      CHECK(box_path("save/backups/card_a", "save") == storage::to_utf8(fs::path("save") / "backups" / "card_a"));
      CHECK(box_path("save", "save") == "save" && box_path("saves/card_a", "save") == "saves/card_a");
      CHECK(box_path("", "save").empty() && box_path("save/card_a", "") == "save/card_a");
      CHECK(box_text("Kept as:\nsave/card_a/x.gci.bad", "save") ==
            "Kept as:\n" + storage::to_utf8(fs::path("save") / "card_a" / "x.gci.bad"));
#ifdef _WIN32
      const std::string top = "C:\\Games\\ProjectZero", save = top + "\\save";  // a play folder and its save folder
      CHECK(box_path(save + "\\backups\\card_a", save) == "save\\backups\\card_a");  // inside
      CHECK(box_path(save + "\\card_a\\8P-GFZE-f_zero.dat.gci.bad", save) ==
            "save\\card_a\\8P-GFZE-f_zero.dat.gci.bad");
      CHECK(box_path(save, save) == save && box_path(save + "\\", save) == save + "\\");  // the folder itself: in full
      CHECK(box_path(top + "\\saves\\card_a", save) == top + "\\saves\\card_a");  // outside, with the same start
      CHECK(box_path(top + "\\gx.ciso", save) == top + "\\gx.ciso");
      CHECK(box_path(save + "\\..\\data\\gx.ciso", save) == save + "\\..\\data\\gx.ciso");
      // another drive; / and \ mixed; the drive letter and the names in any case
      CHECK(box_path("D:\\Games\\ProjectZero\\save\\card_a", save) == "D:\\Games\\ProjectZero\\save\\card_a");
      CHECK(box_path("C:/Games/ProjectZero\\save/backups\\card_a", "C:/Games/ProjectZero/save/") ==
            "save\\backups\\card_a");
      CHECK(box_path("c:\\games\\projectzero\\Save\\card_a", save) == "Save\\card_a");
      CHECK(box_path("C:\\save\\card_a", "C:\\") == "C:\\save\\card_a");  // a drive's root has no name of its own
      CHECK(box_text("Kept as:\n" + save + "\\card_a\\x.gci.bad\n\nThe backups are in:\n" + save + "\\backups", save) ==
            "Kept as:\nsave\\card_a\\x.gci.bad\n\nThe backups are in:\nsave\\backups");
      const std::string others = "Already running with these saves:\n" + save + "\n\nThe disc:\nD:\\Games\\gx.ciso\n";
      CHECK(box_text(others, save) == others);
#endif
    }

    CHECK(storage::write_atomic(dir / "memcard.ini", std::string("slot_a = nt\nslot_b = none\n")));
    restart();
    card::set_save_check(fake_check);
    card::set_save_describer(fake_describe);
    const fs::path nt = dir / "nt", store = dir / "backups" / "nt";
    const std::string host = "8P-GFZE-save.dat.gci", card_dir = storage::to_utf8(nt);
    const fs::path live = nt / host;
    CARDFileInfo f{};
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(CARDCreate(0, "save.dat", 2 * 8192, &f) == CARD_RESULT_READY);
    for (int n = 1; n <= 4; n++) {  // versions 1..3 become backups, 2 minutes apart
      advance_virtual_time(OSSecondsToTicks(OSTime{120}));
      CHECK(CARDWrite(&f, save_version(n).data(), 2 * 8192, 0) == CARD_RESULT_READY);
    }
    CHECK(CARDClose(&f) == CARD_RESULT_READY);
    CHECK(card::describe_file(card_dir, host) == "the test save");
    CHECK(card::describe_file(card_dir, "card.ini").find("card.ini") != std::string::npos);
    CHECK(card::describe_file(card_dir, "8P-GFZE-other.dat.gci") == "the save \"other.dat\"");  // from its name only
    card::SaveBackups sb = card::backups_of(card_dir, host);
    CHECK(sb.present && sb.slot == 0 && sb.versions.size() == 3);
    if (sb.versions.size() == 3) {
      CHECK(!sb.versions[0].damaged && !sb.versions[0].current && sb.versions[0].size == 64 + 2 * 8192);
      CHECK(sb.versions[0].time > sb.versions[1].time && sb.versions[1].time > sb.versions[2].time);
      CHECK(data_of(storage::from_utf8(sb.versions[2].path)) == save_version(1));
    }
    // The game has the card mounted: no restore underneath it.
    std::string error;
    CHECK(!card::restore_version(card_dir, host, sb.versions.back().path, error) &&
          error.find("using memory card A") != std::string::npos && data_of(live) == save_version(4));

    // During play: the game mounts a card with a damaged save. The hook runs inside the mount, before the game reads
    // the card; the player chooses an older backup there, so that is what the game reads.
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    flip_byte(live, 64 + 300);
    card::take_recovery_events();
    card::set_recovery_hook(notice_hook);
    const std::string oldest = card::format_card_time(sb.versions[2].time);
    g_ui.reset({"Choose another backup", oldest, "OK"});
    g_hook_calls = 0;
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(g_hook_calls == 1 && g_ui.titles.size() == 3);
    if (g_ui.titles.size() == 3) {
      CHECK(g_ui.texts[0].find("The test save on memory card A was damaged (the game's checksum does not match)") == 0);
      CHECK(g_ui.texts[0].find("repaired automatically from its backup of " +
                               card::format_card_time(sb.versions[0].time)) != std::string::npos);
      CHECK(g_ui.buttons[0] == std::vector<std::string>({"OK", "Choose another backup...", "Saves Folder"}));
      // the list: newest first, without the version in use now (the newest backup, just restored)
      CHECK(g_ui.buttons[1] ==
            std::vector<std::string>({card::format_card_time(sb.versions[1].time), oldest, "Cancel"}));
      CHECK(g_ui.texts[1].find("17 KB") != std::string::npos);
      CHECK(g_ui.texts[2].find("is now the version of " + oldest) != std::string::npos);
    }
    CHECK(CARDOpen(0, "save.dat", &f) == CARD_RESULT_READY);
    std::vector<uint8_t> got(2 * 8192);
    CHECK(CARDRead(&f, got.data(), 2 * 8192, 0) == CARD_RESULT_READY && got == save_version(1));
    CHECK(CARDClose(&f) == CARD_RESULT_READY);
    // Nothing lost: the damaged file is aside, the version that was in use (3) is a backup again, none rotated out.
    sb = card::backups_of(card_dir, host);
    CHECK(sb.versions.size() == 3 && fs::exists(nt / (host + ".bad")));
    if (sb.versions.size() == 3) {
      CHECK(data_of(storage::from_utf8(sb.versions[0].path)) == save_version(3) && sb.versions[2].current);
    }

    // A damaged save without an intact backup: [OK] [Saves Folder] only; the folder button keeps the notice open.
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    CHECK(storage::write_atomic(dir / "memcard.ini", std::string("slot_a = nt\nslot_b = none\nbackup_count = 0\n")));
    restart();
    card::set_save_check(fake_check);
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY &&
          CARDCreate(0, "lone.dat", 8192, &f) == CARD_RESULT_READY);
    {
      std::vector<uint8_t> d(8192, 0x11);
      const uint16_t sum = data_sum(d.data(), d.size());
      d[0] = static_cast<uint8_t>(sum), d[1] = static_cast<uint8_t>(sum >> 8);
      CHECK(CARDWrite(&f, d.data(), 8192, 0) == CARD_RESULT_READY);
    }
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    flip_byte(nt / "8P-GFZE-lone.dat.gci", 64 + 9);
    g_ui.reset({"Saves Folder", "OK"});
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY);
    CHECK(g_ui.texts.size() == 2 && g_ui.said("could not be repaired") && g_ui.said("offer to delete it") &&
          g_ui.said("A copy of the damaged file is kept as") &&
          g_ui.said(storage::to_utf8(fs::path("backups") / "nt")));
    {  // the text keeps the full paths (it is what the log gets); a message box shows them from the save folder on
      const std::string full = storage::to_utf8((dir / "backups" / "nt").lexically_normal().make_preferred());
      const std::string in_box = card::notice::box_text(g_ui.texts[0], storage::to_utf8(dir));
      CHECK(g_ui.texts[0].find("\n" + full) != std::string::npos && in_box.find(full) == std::string::npos);
      CHECK(in_box.find("\n" + storage::to_utf8(dir.filename() / "backups" / "nt")) != std::string::npos);
      CHECK(in_box.find("\n" + storage::to_utf8(dir.filename() / "nt" / "8P-GFZE-lone.dat.gci.bad")) !=
            std::string::npos);
    }
    CHECK(!g_ui.buttons.empty() && g_ui.buttons[0] == std::vector<std::string>({"OK", "Saves Folder"}));
    CHECK(g_ui.opened.size() == 1 && fs::equivalent(storage::from_utf8(g_ui.opened[0]), nt));
    card::set_recovery_hook(nullptr);
    CHECK(CARDDelete(0, "lone.dat") == CARD_RESULT_READY);  // damaged: no version (none could be restored)
    CHECK(!fs::exists(store / "8P-GFZE-lone.dat.gci") && fs::exists(nt / "8P-GFZE-lone.dat.gci.bad"));

    // fzgx --restore-saves with the game closed: a deleted save comes back; the save that is there is kept first
    // (also with backup_count = 0).
    CHECK(CARDDelete(0, "save.dat") == CARD_RESULT_READY);  // backup_count 0: no new version
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    card::shutdown();
    card::set_save_check(fake_check);
    sb = card::backups_of(card_dir, host);
    CHECK(!sb.present && sb.versions.size() == 3);
    g_ui.reset({"Start", "Choose a backup", card::format_card_time(sb.versions[0].time), "OK", "Quit", "OK"});
    CHECK(card::notice::restore_walk(g_ui, storage::to_utf8(dir)) == 1);
    CHECK(g_ui.said("Save 1 of 1: The test save on memory card A") && g_ui.said("nothing (the save was deleted)") &&
          g_ui.said("1 save was restored"));
    CHECK(data_of(live) == save_version(3));
    restart();
    card::set_save_check(fake_check);
    CHECK(CARDMount(0, work_area, detach) == CARD_RESULT_READY && CARDOpen(0, "save.dat", &f) == CARD_RESULT_READY);
    CHECK(CARDRead(&f, got.data(), 2 * 8192, 0) == CARD_RESULT_READY && got == save_version(3));
    CHECK(CARDWrite(&f, save_version(7).data(), 2 * 8192, 0) == CARD_RESULT_READY);  // backup_count 0: no version
    CHECK(CARDUnmount(0) == CARD_RESULT_READY);
    // Restoring over a save keeps it first (forced: also with backup_count 0, and no version is rotated out); a
    // damaged backup is refused.
    card::shutdown();
    sb = card::backups_of(card_dir, host);
    const size_t before = sb.versions.size();
    CHECK(before == 3 && !sb.versions.empty() &&
          card::restore_version(card_dir, host, sb.versions.back().path, error) && data_of(live) == save_version(1));
    sb = card::backups_of(card_dir, host);
    CHECK(sb.versions.size() == before + 1 && data_of(storage::from_utf8(sb.versions[0].path)) == save_version(7));
    flip_byte(storage::from_utf8(sb.versions[1].path), 64 + 5);
    CHECK(!card::restore_version(card_dir, host, sb.versions[1].path, error) &&
          error.find("damaged") != std::string::npos);
    // It must fit on the card: a 250-block file of another game leaves no room for the 2 blocks of a deleted save.
    {
      card::DirEntry e;
      std::memcpy(e.gameName, "GXXE", 4);
      std::memcpy(e.company, "01", 2);
      std::strcpy(e.fileName, "big");
      e.length = 250;
      std::vector<uint8_t> b(64 + 250 * 8192, 0x33);
      card::encode_header(e, b.data());
      CHECK(storage::write_atomic(nt / "01-GXXE-big.gci", b.data(), b.size()));
    }
    fs::remove(live, ec);
    CHECK(!card::restore_version(card_dir, host, sb.versions[0].path, error) &&
          error.find("not enough room") != std::string::npos && !fs::exists(live));
    fs::remove(nt / "01-GXXE-big.gci", ec);
    // The walk refuses while another program holds the session (here: no other program, so it asks).
    g_ui.reset({"Quit"});
    CHECK(card::notice::restore_walk(g_ui, storage::to_utf8(dir)) == 0 && !g_ui.said("is running"));
    card::set_save_describer(nullptr);
    card::set_save_check(nullptr);
  }

  card::shutdown();
  fs::remove_all(dir, ec);
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all card tests passed\n");
  return 0;
}
