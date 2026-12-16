// Saves in the application (see save_notices.h): the game's check and words for the card layer, the crash mark, and
// the damaged-save notices (src/port/card/notice.h) as SDL message boxes.
#include "save_notices.h"

#include <SDL3/SDL.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "card/card_internal.h"
#include "card/notice.h"
#include "card/storage.h"
#include "crash.h"
#include "port.h"
#include "save_import_walk.h"

// The game's own check of its memory-card files and its words for them (save_check.c).
extern "C" int save_check_game_file(const uint8_t game_name[4], const uint8_t company[2], const char* file_name,
                                    const uint8_t* data, size_t size);
extern "C" void save_describe_game_file(const uint8_t game_name[4], const uint8_t company[2], const char* file_name,
                                        const uint8_t* data, size_t size, char* out, size_t out_size);

namespace fzgx::app {

namespace {

namespace card = fzgx::port::card;

card::SaveCheck check(const card::DirEntry& e, const uint8_t* data, size_t size) {
  const int r = save_check_game_file(e.gameName, e.company, e.fileName, data, size);
  return r == 2   ? card::SaveCheck::kConsoleFile
         : r > 0  ? card::SaveCheck::kValid
         : r == 0 ? card::SaveCheck::kDamaged
                  : card::SaveCheck::kUnknown;
}

std::string describe(const card::DirEntry& e, const uint8_t* data, size_t size) {
  char words[160] = "";
  save_describe_game_file(e.gameName, e.company, e.fileName, data, size, words, sizeof words);
  return words;
}

// "file:///C:/Games/ProjectZero/save/card_a" for SDL_OpenURL (UTF-8 bytes outside the unreserved set percent-encoded).
std::string file_url(const std::string& path) {
  std::string url = "file://";
  if (path.empty() || (path[0] != '/' && path[0] != '\\')) url += '/';
  for (const unsigned char ch : path) {
    if (ch == '\\') {
      url += '/';
    } else if (std::isalnum(ch) || std::strchr("-._~/:", ch)) {
      url += static_cast<char>(ch);
    } else {
      char esc[4];
      std::snprintf(esc, sizeof esc, "%%%02X", ch);
      url += esc;
    }
  }
  return url;
}

// The notices as SDL message boxes; everything they say and what the player answers also goes to the log. A box
// shows the paths inside the save folder from the save folder's own name on (card::notice::box_text: a task dialog
// cuts a long path in its middle), the log keeps them in full. A fullscreen game window leaves fullscreen while they
// are open (a message box is not shown over a fullscreen picture on every system) and goes back to it afterwards.
class SdlUi : public card::notice::Ui {
 public:
  explicit SdlUi(SDL_Window* window) : window_(window) {}
  ~SdlUi() override {
    if (left_fullscreen_) SDL_SetWindowFullscreen(window_, true);
  }

  int ask(Kind kind, const std::string& title, const std::string& text, const std::vector<std::string>& buttons,
          int default_button, int cancel_button) override {
    leave_fullscreen();
    std::printf("[saves] %s\n%s\n", title.c_str(), text.c_str());
    std::vector<SDL_MessageBoxButtonData> b(buttons.size());
    for (size_t i = 0; i < buttons.size(); i++) {
      b[i].buttonID = static_cast<int>(i);
      b[i].text = buttons[i].c_str();
      b[i].flags = (static_cast<int>(i) == default_button ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : 0u) |
                   (static_cast<int>(i) == cancel_button ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT : 0u);
    }
    SDL_MessageBoxData d{};
    d.flags = (kind == Kind::kError     ? SDL_MESSAGEBOX_ERROR
               : kind == Kind::kWarning ? SDL_MESSAGEBOX_WARNING
                                        : SDL_MESSAGEBOX_INFORMATION) |
              SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT;
    d.window = window_;
    d.title = title.c_str();
    const std::string shown = card::notice::box_text(text, fzgx::port::options().save_dir);
    d.message = shown.c_str();
    d.numbuttons = static_cast<int>(b.size());
    d.buttons = b.data();
    int id = -1;
    const crash::Wait reading;  // the player reads the message: no new pictures meanwhile, not a hang (crash.h)
    if (!SDL_ShowMessageBox(&d, &id)) {
      std::fprintf(stderr, "[saves] cannot show the message: %s\n", SDL_GetError());
      id = -1;
    }
    const int chosen = id >= 0 && id < static_cast<int>(buttons.size()) ? id : cancel_button;
    std::printf("[saves] -> %s\n",
                chosen >= 0 && chosen < static_cast<int>(buttons.size()) ? buttons[chosen].c_str() : "(closed)");
    std::fflush(stdout);
    return chosen;
  }

  void open_folder(const std::string& path) override {
    std::printf("[saves] opening the folder %s\n", path.c_str());
    if (!SDL_OpenURL(file_url(path).c_str()))
      std::fprintf(stderr, "[saves] cannot open %s: %s\n", path.c_str(), SDL_GetError());
  }

 private:
  void leave_fullscreen() {
    if (left_fullscreen_ || !window_ || !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN)) return;
    SDL_SetWindowFullscreen(window_, false);
    SDL_SyncWindow(window_);
    left_fullscreen_ = true;
  }

  SDL_Window* window_;
  bool left_fullscreen_ = false;
};

// Without a player at the screen (headless, scripted runs): the same notices go only to the log, answered with their
// default button (OK: nothing is restored by choice).
class LogUi : public card::notice::Ui {
 public:
  int ask(Kind, const std::string& title, const std::string& text, const std::vector<std::string>& buttons,
          int default_button, int) override {
    std::printf("[saves] %s\n%s\n[saves] -> %s (no message box in this run)\n", title.c_str(), text.c_str(),
                default_button >= 0 && default_button < static_cast<int>(buttons.size())
                    ? buttons[default_button].c_str()
                    : "-");
    std::fflush(stdout);
    return default_button;
  }
  void open_folder(const std::string&) override {}
};

SDL_Window* g_window = nullptr;
bool g_dialogs = false;

void show_pending();
void SDLCALL show_on_main_thread(void*) { show_pending(); }

// The start, and the card layer's recovery hook inside a mount (on the game context, which is the main thread in this
// game; the game waits for its mount while the messages are open, and a backup the player chooses there is what it
// then reads): the notices of the damaged saves found since the last call.
void show_pending() {
  if (!g_dialogs) {  // tests, scripted runs: only the log
    LogUi ui;
    card::notice::show_recovery_events(ui);
    return;
  }
  if (!SDL_IsMainThread()) {  // windows belong to the main thread: shown at its next event pump
    SDL_RunOnMainThread(show_on_main_thread, nullptr, false);
    return;
  }
  SdlUi ui(g_window);
  card::notice::show_recovery_events(ui);
}

void install_game_knowledge() {
  card::set_save_check(check);
  card::set_save_describer(describe);
}

}  // namespace

bool saves_begin(SDL_Window* window, bool dialogs) {
  install_game_knowledge();
  if (card::session_running_elsewhere()) {
    const std::string msg =
        "Project Zero is already running with these saves (the game, or \"Restore a save backup\"):\n" +
        fzgx::port::storage::to_utf8(fzgx::port::storage::from_utf8(fzgx::port::options().save_dir).make_preferred()) +
        "\n\nClose it first.";
    std::fprintf(stderr, "%s\n", msg.c_str());
    if (dialogs) {
      SdlUi ui(window);
      ui.ask(card::notice::Ui::Kind::kError, "Project Zero", msg, {"OK"}, 0, 0);
    }
    return false;
  }
  card::begin_session();  // after a crash: every save is checked (and repaired) now
  g_window = window;
  g_dialogs = dialogs;
  card::set_recovery_hook(show_pending);
  show_pending();  // what the check after a crash found, before the game starts
  return true;
}

int run_restore_saves(const std::string& data_dir, const std::string& save_dir) {
  std::error_code ec;
  std::filesystem::create_directories(fzgx::port::storage::from_utf8(save_dir), ec);
  fzgx::port::InitOptions po;
  po.data_dir = data_dir;  // the disc's game code for the game's check (sys/boot.bin), when the data is there
  po.save_dir = save_dir;
  po.headless = true;
  po.arena_size = 1u << 20;
  fzgx::port::init(po);
  install_game_knowledge();
  SdlUi ui(nullptr);
  if (!card::session_running_elsewhere()) {  // else restore_walk says so
    card::begin_session();                   // the check after a crash of the game happens here too
    card::notice::show_recovery_events(ui);
  }
  card::notice::restore_walk(ui, save_dir);
  return 0;
}

int run_import_saves(const std::string& data_dir, const std::string& save_dir, const std::vector<std::string>& files) {
  std::error_code ec;
  std::filesystem::create_directories(fzgx::port::storage::from_utf8(save_dir), ec);
  fzgx::port::InitOptions po;
  po.data_dir = data_dir;  // the disc's game code for the game's check (sys/boot.bin), when the data is there
  po.save_dir = save_dir;
  po.headless = true;
  po.arena_size = 1u << 20;
  fzgx::port::init(po);
  install_game_knowledge();
  SdlUi ui(nullptr);
  if (!card::session_running_elsewhere()) {  // else import_saves says so
    card::begin_session();                   // the check after a crash of the game happens here too
    card::notice::show_recovery_events(ui);
  }
  const int result = import_saves(ui, save_dir, files);
  fzgx::port::storage::wait_pending();  // the card's files on the disk before the program ends
  return result;
}

}  // namespace fzgx::app
