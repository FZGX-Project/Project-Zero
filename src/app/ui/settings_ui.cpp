// The settings screen: frame, sidebar, bottom bar and the pages other than Controls (controls_page.cpp).
// docs/SETTINGS.md.
#include "settings_ui.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "audio/audio_port.h"
#include "card/backup.h"
#include "card/storage.h"
#include "diag.h"
#include "diag_util.h"
#include "extract.h"
#include "fps_counter.h"
#include "licenses_table.h"
#include "render.h"
#include "stall.h"
#include "ui.h"
#include "version.h"
#include "vi/vi_port.h"
#include "wide_screen_game.h"

// the game's machines' shadows drawn again (src/game/main/car.c; the shadow quality option, apply_picture_options)
extern "C" void car_port_shadows_redraw(void);

namespace fzgx::app::ui {

namespace fs = std::filesystem;
namespace storage = fzgx::port::storage;
using settings::Settings;

namespace {

enum DialogTarget { kDialogDisc = 1, kDialogData, kDialogSlotA, kDialogSlotB, kDialogImport };

const ImVec4 kGood(0.45f, 0.85f, 0.45f, 1.0f);
const ImVec4 kWarn(1.00f, 0.75f, 0.30f, 1.0f);
const ImVec4 kBad(1.00f, 0.42f, 0.38f, 1.0f);
const ImVec4 kAccent(1.00f, 0.55f, 0.12f, 1.0f);

constexpr const char* kPageTitles[] = {"Game",  "Graphics",    "Audio",   "Controls",
                                       "Saves", "Diagnostics", "Hotkeys", "About"};
constexpr const char* kPageNames[] = {"game",  "graphics",    "audio",   "controls",
                                      "saves", "diagnostics", "hotkeys", "about"};

// the bottom bar: its checkbox, and its buttons' widths at scale 1
constexpr const char* kShowLauncher = "Show this launcher at start";
constexpr float kStartWidth = 200.0f, kQuitWidth = 120.0f, kRestartWidth = 170.0f;

struct WindowSize {
  int w, h;
  const char* note;
};
constexpr WindowSize kWindowSizes[] = {{640, 480, "4:3, the console's size"},
                                       {960, 720, "4:3"},
                                       {1280, 960, "4:3"},
                                       {1600, 1200, "4:3"},
                                       {1920, 1440, "4:3"},
                                       {1280, 720, "16:9"},
                                       {1600, 900, "16:9"},
                                       {1920, 1080, "16:9"},
                                       {2560, 1440, "16:9"},
                                       {3840, 2160, "16:9"},
                                       {2560, 1080, "21:9"},
                                       {3440, 1440, "21:9"}};

float S() { return ui::scale(); }

// A two-column form: the setting's name on the left, its control on the right.
bool begin_form(const char* id) {
  if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit)) return false;
  ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, 250.0f * S());
  ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
  return true;
}
void row(const char* label, const char* help = nullptr) {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(label);
  tag((std::string("row:") + label).c_str());  // (development scripts: "hover row:<label>" shows its help)
  if (help) ui::item_tooltip(help);
  ImGui::TableSetColumnIndex(1);
}
void hint(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

// A control's width: `w` at scale 1, but never more than what is left of the line (small windows).
float W(float w) { return std::min(w * S(), ImGui::GetContentRegionAvail().x); }
// The next widget (`width` wide) on the same line when it fits there, else on a new line.
void same_line_if(float width) {
  ImGui::SameLine();
  if (ImGui::GetContentRegionAvail().x < width) ImGui::NewLine();
}
void inline_hint(const char* text) {
  same_line_if(ImGui::CalcTextSize(text).x);
  ImGui::TextDisabled("%s", text);
}
float radio_width(const char* label) {
  return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label).x;
}

// Text input over a std::string (ImGui's own takes a char buffer).
bool input_string(const char* id, std::string& s, float width = -1.0f) {
  char buf[1024];
  std::snprintf(buf, sizeof buf, "%s", s.c_str());
  ImGui::SetNextItemWidth(width < 0 ? -FLT_MIN : width);
  if (!ImGui::InputText(id, buf, sizeof buf)) return false;
  s = buf;
  return true;
}

std::string program_dir_relative(const std::string& base, const std::string& value) {
  if (value.empty()) return "";
  const fs::path p = storage::from_utf8(value);
  fs::path full = p.is_absolute() ? p : storage::from_utf8(base) / p;
  return storage::to_utf8(full.make_preferred());
}

bool folder_exists(const std::string& utf8) {
  std::error_code ec;
  return !utf8.empty() && fs::is_directory(storage::from_utf8(utf8), ec);
}

std::string scale_label(int scale) {
  if (scale <= 0) return "Automatic (from the window's height)";
  char b[64];
  std::snprintf(b, sizeof b, "%dx  (%d x %d)", scale, 640 * scale, 480 * scale);
  return b;
}

}  // namespace

// ---- background work: the disc's extraction --------------------------------------------------------------------

struct SettingsUi::Extraction {
  std::thread worker;
  std::atomic<size_t> done{0}, total{0};
  std::atomic<bool> finished{false};
  bool ok = false;
  std::mutex m;
  std::string message, error;
  ~Extraction() {
    if (worker.joinable()) worker.join();
  }
};

SettingsUi::SettingsUi(const Env& env, const Settings& app, const pad::Settings& pad, const card::SlotSettings& slots)
    : env_(env),
      app_(app),
      app_at_start_(env.started ? *env.started : app),
      pad_(pad),
      slots_(slots),
      app_opened_(app),
      pad_opened_(pad),
      slots_opened_(slots) {
  refresh_gamepads();
  if (!data_ready()) page_ = Page::Game;
}

SettingsUi::~SettingsUi() {
  extraction_.reset();  // waits for a running extraction
  close_gamepads();
  if (restore_) {
    SDL_DestroyProcess(restore_);  // the walk goes on in its own process
    restore_ = nullptr;
  }
}

const char* SettingsUi::page_name(Page p) {
  const int i = (int)p;
  return i >= 0 && i < (int)Page::Count ? kPageNames[i] : "";
}

SettingsUi::Action SettingsUi::take_action() {
  const Action a = action_;
  action_ = Action::None;
  return a;
}

void SettingsUi::set_status(const std::string& text, bool error) {
  status_ = text;
  status_error_ = error;
  status_ms_ = SDL_GetTicks();
}

std::string SettingsUi::data_dir() const {
  if (app_.data_dir.empty()) return env_.default_data_dir;
  const fs::path p = storage::from_utf8(app_.data_dir);
  if (p.is_absolute() || env_.default_data_dir.empty()) return app_.data_dir;
  return storage::to_utf8(storage::from_utf8(env_.default_data_dir).parent_path() / p);  // relative: to the program
}

bool SettingsUi::data_ready() const {
  const std::string dir = data_dir();
  if (dir != data_checked_) {  // a file check per change of the folder, not per frame
    data_checked_ = dir;
    data_valid_ = fzgx::data_folder_is_valid(dir);
  }
  return data_valid_;
}

bool SettingsUi::busy() const { return (extraction_ && !extraction_->finished) || restore_ != nullptr; }

bool SettingsUi::save_all(std::string& error) const {
  const fs::path dir = storage::from_utf8(env_.save_dir);
  std::error_code ec;
  fs::create_directories(dir, ec);
  settings::Settings to_save = app_;
  if (before_save) before_save(to_save);
  if (!settings::save(settings::file_path(env_.save_dir), to_save)) {
    error = "could not write " + settings::file_path(env_.save_dir);
    return false;
  }
  const std::string input = storage::to_utf8(dir / "input.ini");
  if (!pad::save_settings(pad_, input)) {
    error = "could not write " + input;
    return false;
  }
  if (!card::save_slot_settings(env_.save_dir, slots_)) {
    error = "could not write " + storage::to_utf8(dir / "memcard.ini");
    return false;
  }
  return true;
}

void SettingsUi::log_changes(const char* who) const {
  constexpr size_t kMaxLines = 16;  // per file
  Settings now = app_;
  now.wide_screen_request = app_opened_.wide_screen_request;  // (the program's own note, not the player's choice)
  std::vector<std::string> lines =
      diag::ini_changes("settings.ini", settings::to_text(app_opened_), settings::to_text(now), kMaxLines);
  for (const std::string& line :
       diag::ini_changes("input.ini", pad::settings_text(pad_opened_), pad::settings_text(pad_), kMaxLines))
    lines.push_back(line);
  for (const std::string& line : diag::ini_changes("memcard.ini", card::slot_settings_text(slots_opened_),
                                                   card::slot_settings_text(slots_), kMaxLines))
    lines.push_back(line);
  for (const std::string& line : lines) std::printf("%s: setting changed: %s\n", who, line.c_str());
  if (!lines.empty()) std::fflush(stdout);
}

// The settings the restart notes compare with: those the program started with, but for the graphics API the one that
// runs now (choosing it needs no restart) and, after a fallback, the chosen one that could not start (choosing it again
// changes nothing for this run; it is tried first at the next start).
Settings SettingsUi::restart_base() const {
  Settings s = app_at_start_;
  if (env_.backend_in_use >= 0) s.backend = app_.backend == env_.backend_failed ? app_.backend : env_.backend_in_use;
  return s;
}

bool SettingsUi::restart_pending() const { return !settings::restart_needed(restart_base(), app_).empty(); }

void SettingsUi::live_changed(const Settings& before) {
  if (on_live_change) on_live_change(before, app_);
}

bool SettingsUi::restart_note(const char* section, const char* key) {
  if (!env_.game_running) return false;
  const settings::Field* f = settings::find_field(section, key);
  if (!f || f->apply != settings::Apply::Restart) return false;
  bool differ = false;
  const Settings base = restart_base();
  if (f->kind == settings::Field::kText)
    differ = app_.*f->s != base.*f->s;
  else if (f->kind == settings::Field::kBool)
    differ = app_.*f->b != base.*f->b;
  else
    differ = app_.*f->i != base.*f->i;
  if (differ) {
    same_line_if(ImGui::CalcTextSize("takes effect after a restart").x);
    ImGui::TextColored(kWarn, "takes effect after a restart");
  }
  return differ;
}

// ---- events and the frame
// --------------------------------------------------------------------------------------------

void SettingsUi::poll_background() {
  take_dialog_result();
  if (extraction_ && extraction_->finished && extraction_->worker.joinable()) {
    extraction_->worker.join();
    data_checked_.clear();  // check the folder again
    if (extraction_->ok) {
      set_status("The game data is ready.");
      if (app_.disc != disc_checked_) identify_disc();
    } else {
      std::lock_guard<std::mutex> lock(extraction_->m);
      set_status("Extraction failed: " + extraction_->error, true);
    }
  }
  if (restore_) {
    int code = 0;
    if (SDL_WaitProcess(restore_, false, &code)) {
      SDL_DestroyProcess(restore_);
      restore_ = nullptr;
      set_status(restore_is_import_ ? "The save import has finished." : "The save restore has finished.");
    }
  }
  if (cap_.active && SDL_GetTicks() - cap_.start_ms > 8000) {  // nobody pressed anything
    cap_ = Capture{};
    set_status("Nothing was pressed: the binding is unchanged.");
  }
  if (rumble_until_ms_ && SDL_GetTicks() > rumble_until_ms_) rumble_until_ms_ = 0;
}

void SettingsUi::draw() {
  poll_background();
  if (app_.disc != disc_checked_) identify_disc();
  ImGuiIO& io = ImGui::GetIO();
  // a gamepad came or went (the input thread's list changed; SDL's event for it may come before or after that)
  if (pad::host::generation() != pads_generation_) refresh_gamepads();
  // gamepad navigation pauses while the button just captured is still held (it would press the focused widget)
  if (nav_pad_suppressed_) {
    bool held = false;
    for (const auto& [id, gp] : pads_) {
      pad::GamepadState st;
      if (!pad::host::state(id, st)) continue;
      for (int b = 0; b < pad::kMaxGpButtons && b < SDL_GAMEPAD_BUTTON_COUNT && !held; b++) held = st.button[b];
      for (int a = 0; a < pad::kMaxGpAxes && a < SDL_GAMEPAD_AXIS_COUNT && !held; a++)
        held = std::abs(st.axis[a]) > 10000.0f / 32767.0f;  // a stick or trigger still moved
    }
    if (!held) nav_pad_suppressed_ = false;
  }
  // the Controls page's controller picture is a button test: while the mouse pointer rests on it (in the last frame;
  // the page sets it again below), gamepad buttons only light it up, they do not move through the menu or press a
  // widget (A would toggle a checkbox, start a binding's capture or restart SDL's gamepads)
  const bool on_test_view = test_view_hovered_;
  test_view_hovered_ = false;
  if (nav_pad_suppressed_ || cap_.active || on_test_view)
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
  else
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;

  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImVec2 pos = vp->WorkPos, size = vp->WorkSize;
  // a slider of the window's picture (Sharpening, Brightness) held in the last frame: the in-game menu turns mostly
  // see-through while it is dragged, so that the paused picture behind it shows the change
  const bool see_through = see_through_;
  see_through_ = false;
  if (env_.game_running) {
    // the in-game menu: a little smaller than the window and see-through, the paused game shows around and behind it
    const float m = std::min(size.x, size.y) * 0.03f;
    pos = ImVec2(pos.x + m, pos.y + m);
    size = ImVec2(size.x - 2 * m, size.y - 2 * m);
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), child = ImGui::GetStyleColorVec4(ImGuiCol_ChildBg);
    bg.w = see_through ? 0.25f : 0.86f;
    child.w = see_through ? 0.15f : 0.72f;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, child);
  }
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  const ImGuiWindowFlags full = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
  ImGui::Begin("##settings", nullptr, full);
  draw_header();
  const BarStatus bar = bar_status();  // (a status line above the bar takes room from the page)
  const float bottom =
      ImGui::GetFrameHeightWithSpacing() * 1.6f + ImGui::GetStyle().ItemSpacing.y + (bar.above ? bar.height : 0.0f);
  const float h = ImGui::GetContentRegionAvail().y - bottom;
  ImGui::BeginChild("##sidebar", ImVec2(190.0f * S(), h), ImGuiChildFlags_None);
  draw_sidebar();
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("##page", ImVec2(0, h), ImGuiChildFlags_AlwaysUseWindowPadding);
  {  // development scripts (launcher.h "click"): the page's visible part, and a scroll to a widget outside it
    const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    tag_rect("page.view", p.x, p.y, p.x + sz.x, p.y + sz.y);
    if (scroll_page_ != 0.0f) {
      ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + scroll_page_, 0.0f, ImGui::GetScrollMaxY()));
      scroll_page_ = 0.0f;
    }
  }
  switch (page_) {
    case Page::Game:
      page_game();
      break;
    case Page::Graphics:
      page_graphics();
      break;
    case Page::Audio:
      page_audio();
      break;
    case Page::Controls:
      page_controls();
      break;
    case Page::Saves:
      page_saves();
      break;
    case Page::Diagnostics:
      page_diagnostics();
      break;
    case Page::Hotkeys:
      page_hotkeys();
      break;
    case Page::About:
      page_about();
      break;
    case Page::Count:
      break;
  }
  ImGui::EndChild();
  draw_bottom_bar(bar);
  ImGui::End();
  if (env_.game_running) ImGui::PopStyleColor(2);

  // the capture prompt over everything
  if (cap_.active) {
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.98f);
    ImGui::Begin("##capture", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::TextColored(kAccent, "%s", cap_.what.c_str());
    const bool pad_slot = !cap_.hotkey && cap_.slot == 2;
    ImGui::TextUnformatted(pad_slot ? "Press a button or move a stick or trigger on the gamepad." : "Press a key.");
    hint("Escape: cancel    Delete or Backspace: no binding");
    ImGui::End();
  }
}

void SettingsUi::draw_header() {
  ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.7f);
  ImGui::TextColored(kAccent, "Project Zero");
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled(env_.game_running ? "settings (the game is paused)" : "launcher");
  const std::string version = std::string("version ") + fzgx_version;
  const float w = ImGui::CalcTextSize(version.c_str()).x;
  ImGui::SameLine();
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
  ImGui::TextDisabled("%s", version.c_str());
  ImGui::Separator();
  if (!env_.game_running && !env_.backend_notice.empty()) {  // the launcher after a graphics API fallback: one notice
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    ImGui::TextWrapped("%s", env_.backend_notice.c_str());
    ImGui::PopStyleColor();
  }
}

void SettingsUi::draw_sidebar() {
  for (int i = 0; i < (int)Page::Count; i++) {
    const bool sel = page_ == (Page)i;
    char label[64];
    std::snprintf(label, sizeof label, "%s##page%d", kPageTitles[i], i);
    if (sel) ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    if (ImGui::Selectable(label, sel, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetFrameHeight() * 1.25f)))
      page_ = (Page)i;
    if (sel) ImGui::PopStyleColor();
    tag((std::string("page.") + kPageNames[i]).c_str());
  }
}

// The bar's buttons at its right end: Restart now (the in-game menu, when settings that apply at the next start were
// changed), Start game / Back to the game, Quit.
float SettingsUi::bar_buttons_width(bool restart) const {
  const float sp = ImGui::GetStyle().ItemSpacing.x;
  return kStartWidth * S() + sp + kQuitWidth * S() + (restart ? kRestartWidth * S() + sp : 0.0f);
}

SettingsUi::BarStatus SettingsUi::bar_status() const {
  BarStatus b;
  b.shown = !status_.empty() && (status_error_ || SDL_GetTicks() - status_ms_ < 8000);
  if (!b.shown) return b;
  const ImGuiStyle& style = ImGui::GetStyle();
  const float row = ImGui::GetContentRegionAvail().x;  // (at a line's start: the bar's whole row)
  const float check = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(kShowLauncher).x;
  const bool restart = env_.game_running && restart_pending();
  b.width = row - check - bar_buttons_width(restart) - 2.0f * style.ItemSpacing.x;
  // beside the checkbox when it fits there in two lines (the bar is one and a half buttons high)
  if (b.width >= 100.0f * S() &&
      ImGui::CalcTextSize(status_.c_str(), nullptr, false, b.width).y <= ImGui::GetFrameHeight() * 1.5f) {
    b.height = ImGui::CalcTextSize(status_.c_str(), nullptr, false, b.width).y;
    return b;
  }
  b.above = true;
  b.width = row;
  b.height = ImGui::CalcTextSize(status_.c_str(), nullptr, false, row).y + style.ItemSpacing.y;
  return b;
}

void SettingsUi::draw_bottom_bar(const BarStatus& bar) {
  // the status line (errors stay, other messages for 8 s), wrapped where bar_status put it
  auto status_text = [&](float width) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::PushStyleColor(ImGuiCol_Text, status_error_ ? kBad : kGood);
    ImGui::TextUnformatted(status_.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
  };
  if (bar.shown && bar.above) status_text(bar.width);
  ImGui::Separator();
  const float bh = ImGui::GetFrameHeight() * 1.5f;
  const float x0 = ImGui::GetCursorPosX(), row = ImGui::GetContentRegionAvail().x;
  const float y0 = ImGui::GetCursorPosY();  // the bar's row: buttons bh high, text centred on them
  bool show = app_.show_launcher;
  ImGui::SetCursorPosY(y0 + (bh - ImGui::GetFrameHeight()) * 0.5f);
  if (ImGui::Checkbox(kShowLauncher, &show)) app_.show_launcher = show;
  tag("show_launcher");
  ui::item_tooltip("Off: the game starts at once. Start the program with --launcher to see it again.");
  if (bar.shown && !bar.above) {
    ImGui::SameLine();
    ImGui::SetCursorPosY(y0 + std::max(0.0f, (bh - bar.height) * 0.5f));
    status_text(bar.width);
  }
  const char* start_label = env_.game_running ? "Back to the game" : "Start game";
  const float bw = kStartWidth * S(), qw = kQuitWidth * S(), rw = kRestartWidth * S();
  const bool restart = env_.game_running && restart_pending();
  // the buttons at the bar's right end, whatever is left of them (never pushed off by a long status line)
  ImGui::SameLine();
  ImGui::SetCursorPosX(x0 + std::max(0.0f, row - bar_buttons_width(restart)));
  ImGui::SetCursorPosY(y0);
  if (restart) {  // the in-game menu: settings that apply at the next start were changed
    if (ImGui::Button("Restart now", ImVec2(rw, bh))) confirm_ = Action::Restart;
    tag("restart");
    ui::item_tooltip("Saves the settings and starts the program again with them.");
    ImGui::SameLine();
    ImGui::SetCursorPosY(y0);
  }
  const bool can_start = !busy() && (env_.game_running || data_ready());  // the running game keeps its data folder
  ImGui::BeginDisabled(!can_start);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.42f, 0.06f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.55f, 0.12f, 1.0f));
  if (ImGui::Button(start_label, ImVec2(bw, bh))) action_ = Action::Start;
  ImGui::PopStyleColor(2);
  ImGui::EndDisabled();
  tag("start");
  if (!can_start)
    ui::item_tooltip(busy() ? "Wait until the work in progress has finished."
                            : "The game data is not there yet: see the Game page.");
  ImGui::SameLine();
  ImGui::SetCursorPosY(y0);
  if (ImGui::Button("Quit", ImVec2(qw, bh))) {
    if (env_.game_running)
      confirm_ = Action::Quit;  // asked first: the race in progress would be lost
    else
      action_ = Action::Quit;
  }
  tag("quit");
  draw_confirm();
}

// The in-game menu's question before Quit and Restart now: what the game has not saved is lost.
void SettingsUi::draw_confirm() {
  if (confirm_ == Action::None) return;
  const char* title = confirm_ == Action::Quit ? "Quit the game?##confirm" : "Restart now?##confirm";
  if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                          ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(std::min(560.0f * S(), vp->WorkSize.x - 20.0f), 0.0f));
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) {
    confirm_ = Action::None;  // closed (Escape)
    return;
  }
  if (confirm_ == Action::Quit) {
    ImGui::TextColored(kAccent, "Quit Project Zero?");
    ImGui::TextWrapped(
        "What the game has saved stays: its saves are written when the game says so. A race or cup in progress and "
        "anything else the game has not saved yet is lost. Your settings are saved.");
  } else {
    ImGui::TextColored(kAccent, "Restart the program now?");
    std::string what;
    for (const settings::Field* f : settings::restart_needed(restart_base(), app_))
      what += std::string(what.empty() ? "" : ", ") + f->section + " " + f->key;
    ImGui::TextWrapped("These settings take effect when the program starts again: %s.", what.c_str());
    ImGui::TextWrapped(
        "The program saves your settings, closes and starts again. What the game has saved stays; a race or cup in "
        "progress and anything else the game has not saved yet is lost.");
  }
  ImGui::Spacing();
  const float bw = 180.0f * S();
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.42f, 0.06f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.55f, 0.12f, 1.0f));
  const bool yes = ImGui::Button(confirm_ == Action::Quit ? "Quit" : "Restart", ImVec2(bw, 0));
  ImGui::PopStyleColor(2);
  tag("confirm.yes");
  ImGui::SameLine();
  const bool no = ImGui::Button("Cancel", ImVec2(bw, 0));
  tag("confirm.no");
  if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();  // a stray press keeps playing
  if (yes) action_ = confirm_;
  if (yes || no) {
    confirm_ = Action::None;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// ---- Game ----------------------------------------------------------------------------------------------------------

void SettingsUi::identify_disc() {
  disc_checked_ = app_.disc;
  disc_ok_ = false;
  disc_text_.clear();
  if (app_.disc.empty()) return;
  fzgx::DiscInfo info;
  std::string error;
  if (!fzgx::identify_disc(app_.disc, info, error)) {
    disc_text_ = "Cannot use this file: " + error;
    return;
  }
  if (!info.supported) {
    disc_text_ = "This is \"" + info.title + "\" (" + info.game_id + ", revision " + std::to_string(info.revision) +
                 "). Only F-Zero GX for the USA (GFZE01, revision 0) is supported.";
    return;
  }
  disc_ok_ = true;
  disc_text_ = info.title + " - USA (GFZE01, revision 0)";
}

void SettingsUi::open_dialog(int target, bool folder, const std::string& start) {
  if (!env_.window || (dialog_ && !dialog_->done)) return;
  dialog_ = std::make_shared<FileDialog>();
  dialog_->target = target;
  // the callback may run on another thread; it gets its own reference to the result
  auto* holder = new std::shared_ptr<FileDialog>(dialog_);
  const SDL_DialogFileCallback cb = [](void* user, const char* const* files, int) {
    auto* h = static_cast<std::shared_ptr<FileDialog>*>(user);
    {
      std::lock_guard<std::mutex> lock((*h)->m);
      if (files && files[0]) (*h)->path = files[0];
      for (int i = 0; files && files[i]; i++) (*h)->paths.push_back(files[i]);
      (*h)->done = true;
    }
    delete h;
  };
  const char* where = start.empty() ? nullptr : start.c_str();
  if (folder) {
    SDL_ShowOpenFolderDialog(cb, holder, env_.window, where, false);
  } else if (target == kDialogImport) {  // GameCube / Dolphin saves: several files at once
    static const SDL_DialogFileFilter filters[] = {{"GameCube save (.gci)", "gci"}, {"All files", "*"}};
    SDL_ShowOpenFileDialog(cb, holder, env_.window, filters, 2, where, true);
  } else {
    static const SDL_DialogFileFilter filters[] = {{"GameCube disc image (.ciso, .iso, .gcm)", "ciso;iso;gcm"},
                                                   {"All files", "*"}};
    SDL_ShowOpenFileDialog(cb, holder, env_.window, filters, 2, where, false);
  }
}

void SettingsUi::take_dialog_result() {
  if (!dialog_) return;
  std::string path;
  std::vector<std::string> paths;
  int target = 0;
  {
    std::lock_guard<std::mutex> lock(dialog_->m);
    if (!dialog_->done) return;
    path = dialog_->path;
    paths = dialog_->paths;
    target = dialog_->target;
  }
  dialog_.reset();
  if (path.empty()) return;  // cancelled
  switch (target) {
    case kDialogDisc:
      app_.disc = path;
      break;
    case kDialogData:
      app_.data_dir = path;
      break;
    case kDialogSlotA:
      slots_.slot[0] = path;
      break;
    case kDialogSlotB:
      slots_.slot[1] = path;
      break;
    case kDialogImport:
      start_import(paths);
      break;
    default:
      break;
  }
}

void SettingsUi::start_extraction() {
  if (busy() || !disc_ok_) return;
  extraction_ = std::make_unique<Extraction>();
  Extraction* x = extraction_.get();
  const std::string disc = app_.disc, out = data_dir();
  set_status("Extracting the game data from your disc...");
  x->worker = std::thread([x, disc, out] {
    fzgx::ExtractOptions eo;
    eo.disc_path = disc;
    eo.out_dir = out;
    eo.log = [x](const std::string& s) {
      std::printf("extract: %s\n", s.c_str());
      std::lock_guard<std::mutex> lock(x->m);
      x->message = s;
    };
    eo.progress = [x](size_t done, size_t total) {
      x->total = total;
      x->done = done;
    };
    std::string error;
    const bool ok = fzgx::extract_game_data(eo, error);
    {
      std::lock_guard<std::mutex> lock(x->m);
      x->ok = ok;
      x->error = error;
    }
    x->finished = true;
  });
}

void SettingsUi::page_game() {
  ImGui::SeparatorText("Your disc");
  hint(
      "Pictures, models, sounds, music, movies, courses and the game's long texts (pilot biographies, story and "
      "interview texts) are read from your own disc. The program itself contains the game's menu texts and number "
      "tables, as decompiled code. Your disc image (F-Zero GX, USA) is extracted once into the game data folder.");
  if (begin_form("##game")) {
    row("Disc image", "a .ciso, .iso or .gcm image of your F-Zero GX (USA) disc");
    {
      const float bw = 110.0f * S();
      input_string("##disc", app_.disc, ImGui::GetContentRegionAvail().x - bw - ImGui::GetStyle().ItemSpacing.x);
      tag("game.disc");
      ImGui::SameLine();
      ImGui::BeginDisabled(!env_.window);
      if (ImGui::Button("Browse...##disc", ImVec2(bw, 0))) open_dialog(kDialogDisc, false, "");
      ImGui::EndDisabled();
      if (!app_.disc.empty()) ImGui::TextColored(disc_ok_ ? kGood : kBad, "%s", disc_text_.c_str());
      restart_note("game", "disc");
    }
    row("Game data folder", "where the game data is extracted to (about 1.4 GB)");
    {
      std::string shown = data_dir();
      const float bw = 110.0f * S();
      if (input_string("##data", shown,
                       ImGui::GetContentRegionAvail().x - 2 * bw - 2 * ImGui::GetStyle().ItemSpacing.x))
        app_.data_dir = shown == env_.default_data_dir ? "" : shown;
      ImGui::SameLine();
      ImGui::BeginDisabled(!env_.window || busy());
      if (ImGui::Button("Browse...##data", ImVec2(bw, 0))) open_dialog(kDialogData, true, data_dir());
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::BeginDisabled(app_.data_dir.empty() || busy());
      if (ImGui::Button("Default##data", ImVec2(bw, 0))) app_.data_dir.clear();
      ImGui::EndDisabled();
      if (data_ready())
        ImGui::TextColored(kGood, "The game data is extracted and ready.");
      else
        ImGui::TextColored(kWarn, "No game data here yet: extract it from your disc.");
      restart_note("game", "data_dir");
    }
    row("");
    {
      const bool running = extraction_ && !extraction_->finished;
      ImGui::BeginDisabled(!disc_ok_ || busy() || env_.game_running);
      if (ImGui::Button(data_ready() ? "Extract again" : "Extract the game data", ImVec2(260.0f * S(), 0)))
        start_extraction();
      ImGui::EndDisabled();
      tag("game.extract");
      if (env_.game_running) ui::item_tooltip("Close the game first (the game reads this folder).");
      if (running) {
        const size_t done = extraction_->done, total = extraction_->total;
        char overlay[64];
        if (total == 0) {  // the program files are checked first
          ImGui::ProgressBar(-1.0f * (float)ImGui::GetTime(), ImVec2(-FLT_MIN, 0), "checking the disc...");
        } else {
          std::snprintf(overlay, sizeof overlay, "%zu / %zu files", done, total);
          ImGui::ProgressBar((float)done / (float)total, ImVec2(-FLT_MIN, 0), overlay);
        }
      } else if (!disc_ok_) {
        hint("Choose your disc image above to extract the game data.");
      }
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Saves and settings");
  if (begin_form("##savefolder")) {
    row("Save folder", "memory cards, settings, logs and problem reports; another one: start with --save FOLDER");
    ImGui::TextWrapped("%s", env_.save_dir.c_str());
    if (ImGui::Button("Open##save")) open_folder(env_.save_dir);
    ImGui::EndTable();
  }
  // (at the page's end: the rows above keep their places) applies at once; the in-game menu reads it at every safe
  // point of the game (game_menu.h)
  ImGui::SeparatorText("When the game window is not in front");
  if (begin_form("##not_in_front")) {
    row("The game",
        "what the game does while its window is not in front (another program's window is, or the game is "
        "minimized): it keeps running, as it always did, or it pauses with its sound and goes on when its window is "
        "in front again");
    int v = app_.when_not_in_front == settings::kPauseNotInFront ? 1 : 0;
    ImGui::RadioButton("Keep running", &v, 0);
    tag("game.not_in_front.keep");
    same_line_if(radio_width("Pause"));
    ImGui::RadioButton("Pause", &v, 1);
    tag("game.not_in_front.pause");
    app_.when_not_in_front = v == 1 ? settings::kPauseNotInFront : settings::kKeepRunning;
    if (v == 1)
      hint(
          "The game and its sound wait while another window is in front or the game is minimized, and go on when "
          "you bring its window back to the front.");
    ImGui::EndTable();
  }
}

// ---- Graphics
// --------------------------------------------------------------------------------------------------------

void SettingsUi::page_graphics() {
  const Settings before = app_;
  bool live = false;
  ImGui::SeparatorText("Window");
  if (begin_form("##window")) {
    row("Graphics API",
        env_.game_running
            ? "how the pictures are drawn: Vulkan (the default), or OpenGL if the game does not start or shows wrong "
              "pictures; a change applies at the next start of the program"
            : "how the pictures are drawn: Vulkan (the default), or OpenGL if the game does not start or shows wrong "
              "pictures; a change applies when you start the game");
    {
      static const char* names[] = {"Vulkan", "OpenGL"};
      const int cur = app_.backend == settings::kBackendOpenGL ? 1 : 0;
      ImGui::SetNextItemWidth(W(320));
      const bool open = ImGui::BeginCombo("##backend", names[cur]);
      tag("graphics.backend");  // the combo itself (scripts click it, then an item)
      if (open) {
        for (int i = 0; i < 2; i++) {
          if (ImGui::Selectable(names[i], i == cur))
            app_.backend = i == 1 ? settings::kBackendOpenGL : settings::kBackendVulkan;
          tag(i == 1 ? "graphics.backend.opengl" : "graphics.backend.vulkan");
        }
        ImGui::EndCombo();
      }
      if (env_.game_running) {
        restart_note("graphics", "backend");  // "takes effect after a restart" (Restart now in the bottom bar)
      } else if (env_.backend_in_use >= 0 && app_.backend != restart_base().backend) {
        // the launcher runs on the other one: Start game switches (main.cpp)
        same_line_if(ImGui::CalcTextSize("applies when you start the game").x);
        ImGui::TextColored(kWarn, "applies when you start the game");
      } else {
        inline_hint("(applies when you start the game)");
      }
      const render::DeviceInfo d = render::device_info();  // what draws the pictures now
      if (!d.backend.empty()) hint(("In use: " + d.backend + (d.gpu.empty() ? "" : " on " + d.gpu)).c_str());
      if (!env_.backend_notice.empty()) {  // after a fallback
        ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
        ImGui::TextWrapped("%s", env_.backend_notice.c_str());
        ImGui::PopStyleColor();
      }
    }
    row("Window mode");
    {
      static const char* names[] = {"Window", "Fullscreen", "Borderless fullscreen"};
      ImGui::SetNextItemWidth(W(320));
      live |= ImGui::Combo("##window_mode", &app_.window_mode, names, 3);
      tag("graphics.window_mode");
      inline_hint("(F11 switches)");
    }
    row("Window size", "the window's size in window mode");
    {
      char preview[64];
      std::snprintf(preview, sizeof preview, "%d x %d", app_.window_width, app_.window_height);
      ImGui::SetNextItemWidth(W(320));
      ImGui::BeginDisabled(app_.window_mode != settings::kWindowed);
      if (ImGui::BeginCombo("##window_size", preview)) {
        for (const WindowSize& ws : kWindowSizes) {
          char label[64];
          std::snprintf(label, sizeof label, "%d x %d  (%s)", ws.w, ws.h, ws.note);
          if (ImGui::Selectable(label, ws.w == app_.window_width && ws.h == app_.window_height)) {
            app_.window_width = ws.w;
            app_.window_height = ws.h;
            live = true;
          }
        }
        ImGui::EndCombo();
      }
      same_line_if(220.0f * S());
      int wh[2] = {app_.window_width, app_.window_height};
      ImGui::SetNextItemWidth(W(220));
      if (ImGui::InputInt2("##window_wh", wh, ImGuiInputTextFlags_EnterReturnsTrue)) {
        app_.window_width = std::clamp(wh[0], 320, 16384);
        app_.window_height = std::clamp(wh[1], 240, 16384);
        live = true;
      }
      ImGui::EndDisabled();
    }
    row("Display", "the screen the game appears on");
    {
      std::vector<std::string> names;
      if (env_.window) {
        int count = 0;
        SDL_DisplayID* ids = SDL_GetDisplays(&count);
        for (int i = 0; ids && i < count; i++) {
          const char* n = SDL_GetDisplayName(ids[i]);
          names.push_back(std::to_string(i + 1) + ": " + (n ? n : "display"));
        }
        SDL_free(ids);
      }
      if (names.empty()) names.push_back("1: the primary display");
      const int cur = std::clamp(app_.display, 0, (int)names.size() - 1);
      ImGui::SetNextItemWidth(W(320));
      if (ImGui::BeginCombo("##display", names[cur].c_str())) {
        for (int i = 0; i < (int)names.size(); i++)
          if (ImGui::Selectable(names[i].c_str(), i == cur)) app_.display = i, live = true;
        ImGui::EndCombo();
      }
    }
    row("Vertical sync", "wait for the display's refresh: no tearing");
    live |= ImGui::Checkbox("##vsync", &app_.vsync);
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Picture");
  if (begin_form("##picture")) {
    row("Internal resolution", "the resolution the game is drawn at (the console: 640 x 480)");
    {
      ImGui::SetNextItemWidth(W(320));
      const bool open = ImGui::BeginCombo("##internal_scale", scale_label(app_.internal_scale).c_str());
      tag("graphics.internal_scale");  // the combo itself (scripts click it, then an item)
      if (open) {
        for (int s = 0; s <= 8; s++) {
          if (ImGui::Selectable(scale_label(s).c_str(), s == app_.internal_scale)) app_.internal_scale = s, live = true;
          tag(("graphics.internal_scale." + std::to_string(s)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    row("Scaling into the window",
        "how the picture is fitted into the window: smooth; smooth and even (each window pixel the average of the "
        "picture pixels it covers: no uneven lines or columns when the size changes a lot, e.g. a high internal "
        "resolution in a smaller window); or sharp (the nearest pixel)");
    {
      static const char* names[] = {"Smooth", "Smooth and even (area)", "Sharp (nearest pixel)"};
      const int cur = settings::scaling_mode(app_);
      ImGui::SetNextItemWidth(W(320));
      const bool open = ImGui::BeginCombo("##scaling", names[cur]);
      tag("graphics.scaling");  // the combo itself (scripts click it, then an item)
      if (open) {
        for (int i = 0; i < 3; i++) {
          if (ImGui::Selectable(names[i], i == cur)) settings::set_scaling_mode(app_, i), live = true;
          tag(("graphics.scaling." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    row("Picture shape");
    {
      int v = app_.stretch ? 1 : 0;
      live |= ImGui::RadioButton("Keep its shape (black bars)", &v, 0);
      same_line_if(radio_width("Stretch to the window"));
      live |= ImGui::RadioButton("Stretch to the window", &v, 1);
      app_.stretch = v == 1;
    }
    row("Aspect ratio",
        "races drawn wider than 16:9 (more of the course at the sides); menus and movies stay as the game made them. "
        "Choosing a wider aspect switches the game's own Wide Screen option on (OPTIONS > Screen Mode) at its next "
        "menu. The game's option wins: set to Normal (4:3) there, races stay 4:3 with black bars. Going back here "
        "leaves the game's option as it is (it is yours, saved with your game data)");
    {
      struct Aspect {
        const char* value;
        const char* label;
      };
      static const Aspect aspects[] = {{"game", "The game's own (4:3 / 16:9)"},
                                       {"auto", "Automatic (the window's shape)"},
                                       {"21:9", "21:9 (ultrawide)"},
                                       {"32:9", "32:9 (super ultrawide)"}};
      std::string preview = app_.aspect_ratio;
      for (const Aspect& a : aspects)
        if (storage::lower(app_.aspect_ratio) == a.value) preview = a.label;
      ImGui::SetNextItemWidth(W(320));
      const bool open = ImGui::BeginCombo("##aspect", preview.c_str());
      tag("graphics.aspect");
      if (open) {
        int i = 0;
        for (const Aspect& a : aspects) {
          if (ImGui::Selectable(a.label, storage::lower(app_.aspect_ratio) == a.value))
            app_.aspect_ratio = a.value, live = true;
          tag((std::string("graphics.aspect.") + std::to_string(i++)).c_str());
        }
        ImGui::EndCombo();
      }
      if (settings::aspect_value(app_.aspect_ratio) != -1.0f) inline_hint("turns the game's Wide Screen on");
    }
    row("HUD position",
        "where the race's speed meter, map, times and the pilots' faces are when the picture is wider than 16:9: in "
        "the 16:9 middle, or at the screen's edges (as far from them as on a 16:9 screen)");
    {
      ImGui::BeginDisabled(settings::aspect_value(app_.aspect_ratio) == -1.0f);
      int v = app_.hud_position;
      live |= ImGui::RadioButton("Centered (16:9)", &v, settings::kHudCentered);
      tag("graphics.hud.centered");
      same_line_if(radio_width("Screen edges"));
      live |= ImGui::RadioButton("Screen edges", &v, settings::kHudEdges);
      tag("graphics.hud.edges");
      app_.hud_position = v;
      ImGui::EndDisabled();
    }
    row("Frame rate", "the game itself always runs at 60 steps a second, as on the console");
    {
      static const char* names[] = {"60 (as the console)", "Unlocked, up to the limit"};
      ImGui::SetNextItemWidth(W(320));
      live |= ImGui::Combo("##frame_rate", &app_.frame_rate, names, 2);
      tag("graphics.frame_rate");
      ImGui::BeginDisabled(app_.frame_rate != settings::kFrameRateUnlocked);
      same_line_if(250.0f * S());
      ImGui::SetNextItemWidth(W(250));
      static const int limits[] = {0, 120, 144, 165, 240, 360};
      char preview[48];
      if (app_.frame_rate_limit == 0)
        std::snprintf(preview, sizeof preview, "the display's rate");
      else
        std::snprintf(preview, sizeof preview, "at most %d", app_.frame_rate_limit);
      if (ImGui::BeginCombo("##frame_rate_limit", preview)) {
        for (int l : limits) {
          char label[48];
          if (l == 0)
            std::snprintf(label, sizeof label, "the display's rate");
          else
            std::snprintf(label, sizeof label, "at most %d", l);
          if (ImGui::Selectable(label, l == app_.frame_rate_limit)) app_.frame_rate_limit = l, live = true;
        }
        ImGui::EndCombo();
      }
      ImGui::EndDisabled();
      if (app_.frame_rate == settings::kFrameRateUnlocked)
        hint("Races are drawn with in-between pictures; menus and movies stay at 60.");
    }
    row("Frame-rate counter",
        "a small counter in a corner of the window: the pictures shown a second and, with details, the game's frames "
        "a second, the game's work per frame in ms (the game keeps 60 frames a second while it stays under 16.7 ms), "
        "the internal resolution and the graphics API");
    {
      live |= ImGui::Checkbox("Show##fps_counter", &app_.fps_counter);
      tag("graphics.fps_counter");
      if (app_.key_fps_counter != 0) {
        const std::string key = "(" + settings::key_name(app_.key_fps_counter) + " switches it)";
        inline_hint(key.c_str());
      }
      // (the detail and the corner can be chosen while it is off: F10 shows it in the game)
      int d = app_.fps_counter_detail;
      live |= ImGui::RadioButton("FPS only", &d, settings::kFpsOnly);
      tag("graphics.fps_counter.fps");
      same_line_if(radio_width("FPS + details"));
      live |= ImGui::RadioButton("FPS + details", &d, settings::kFpsDetails);
      tag("graphics.fps_counter.details");
      app_.fps_counter_detail = d;
      static const char* corners[] = {"Top left corner", "Top right corner", "Bottom left corner",
                                      "Bottom right corner"};
      const int cur = std::clamp(app_.fps_counter_corner, 0, 3);
      same_line_if(W(250));
      ImGui::SetNextItemWidth(W(250));
      const bool open = ImGui::BeginCombo("##fps_counter_corner", corners[cur]);
      tag("graphics.fps_counter.corner");  // the combo itself (scripts click it, then an item)
      if (open) {
        for (int i = 0; i < 4; i++) {
          if (ImGui::Selectable(corners[i], i == cur)) app_.fps_counter_corner = i, live = true;
          tag(("graphics.fps_counter.corner." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    ImGui::EndTable();
  }
  // 0.4.0: the other graphics options (docs/SETTINGS.md "Graphics"), in three groups
  ImGui::SeparatorText("Anti-aliasing and sharpening");
  if (begin_form("##antialiasing")) {
    row("Edge smoothing",
        "anti-aliasing of the 3D models' edges. Multisampling (MSAA) smooths the edges of shapes; supersampling also "
        "the edges inside see-through textures (fences, signs, plants) and costs more. 8x needs a graphics card that "
        "offers it (else the most it offers)");
    {
      static const char* names[] = {"Off",           "MSAA 2x",          "MSAA 4x",         "MSAA 8x",
                                    "Supersampling 2x", "Supersampling 4x", "Supersampling 8x"};
      ImGui::SetNextItemWidth(W(320));
      const bool open = ImGui::BeginCombo("##edge_smoothing", names[std::clamp(app_.edge_smoothing, 0, 6)]);
      tag("graphics.edge_smoothing");
      if (open) {
        for (int i = 0; i < 7; i++) {
          if (ImGui::Selectable(names[i], i == app_.edge_smoothing)) app_.edge_smoothing = i, live = true;
          tag(("graphics.edge_smoothing." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    row("Post-process smoothing",
        "anti-aliasing of the finished picture: cheap and on every edge, also softens text a little. FXAA (NVIDIA) is "
        "the fastest, SMAA keeps more detail. Works together with edge smoothing");
    {
      static const char* names[] = {"Off", "FXAA", "SMAA"};
      ImGui::SetNextItemWidth(W(320));
      const bool open = ImGui::BeginCombo("##post_smoothing", names[std::clamp(app_.post_smoothing, 0, 2)]);
      tag("graphics.post_smoothing");
      if (open) {
        for (int i = 0; i < 3; i++) {
          if (ImGui::Selectable(names[i], i == app_.post_smoothing)) app_.post_smoothing = i, live = true;
          tag(("graphics.post_smoothing." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    row("Sharpening",
        "sharpens the picture in the window (edges and fine detail stand out more), the same at every internal "
        "resolution; screenshots and frame dumps stay as the game draws");
    {
      char format[32];
      std::snprintf(format, sizeof format, "%s", app_.sharpening == 0 ? "Off" : "%d %%");
      ImGui::SetNextItemWidth(W(320));
      if (ImGui::SliderInt("##sharpening", &app_.sharpening, 0, 100, format)) {
        app_.sharpening = std::clamp((app_.sharpening + 2) / 5 * 5, 0, 100);  // (steps of 5 %)
        live = true;
      }
      tag("graphics.sharpening");
      see_through_ = see_through_ || (ImGui::IsItemActive() && env_.game_running);
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Textures and models");
  if (begin_form("##textures")) {
    row("Texture filtering",
        "how the 3D world's textures are smoothed: as the game asks (trilinear: its detail levels blended), bilinear "
        "(the detail levels not blended) or nearest (pixelated up close); menus, text and the HUD stay as they are");
    {
      static const char* names[] = {"As the game asks (trilinear)", "Bilinear (detail levels not blended)",
                                    "Nearest (pixelated)"};
      const int cur = std::clamp(app_.texture_filter, 0, 2);
      ImGui::SetNextItemWidth(W(460));  // (its long choices)
      const bool open = ImGui::BeginCombo("##texture_filter", names[cur]);
      tag("graphics.texture_filter");
      if (open) {
        for (int i = 0; i < 3; i++) {
          if (ImGui::Selectable(names[i], i == cur)) app_.texture_filter = i, live = true;
          tag(("graphics.texture_filter." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    row("Texture sharpness",
        "which detail level of the textures is used: sharper shows finer detail farther away (it may shimmer), softer "
        "smooths it; in quarter levels");
    {
      char format[48];
      const int v = app_.texture_sharpness;
      if (v == 0)
        std::snprintf(format, sizeof format, "As the game asks");
      else
        std::snprintf(format, sizeof format, "%s %+.2f", v > 0 ? "Sharper" : "Softer", (double)v / 4.0);
      ImGui::SetNextItemWidth(W(320));
      live |= ImGui::SliderInt("##texture_sharpness", &app_.texture_sharpness, -8, 8, format);
      tag("graphics.texture_sharpness");
    }
    row("Anisotropic filtering",
        "keeps the textures of surfaces seen at a flat angle (the track ahead) sharp; as the game asks = 4x on its "
        "track surfaces; more costs a little more");
    {
      static const char* names[] = {"As the game asks (4x on track surfaces)", "Off (1x)", "2x", "4x", "8x", "16x"};
      const int most = render::max_anisotropy();  // the graphics card's (1: none)
      const int cur = std::clamp(app_.anisotropic, 0, 5);
      ImGui::BeginDisabled(most <= 1);
      ImGui::SetNextItemWidth(W(460));  // (its long choices)
      const bool open = ImGui::BeginCombo("##anisotropic", names[cur]);
      tag("graphics.anisotropic");
      if (open) {
        for (int i = 0; i < 6; i++) {
          const bool over = settings::aniso_count(i) > most;  // more than the graphics card offers
          std::string label = names[i];
          if (over) label += "  (your graphics card: " + std::to_string(most) + "x at most)";
          ImGui::BeginDisabled(over);
          if (ImGui::Selectable(label.c_str(), i == cur)) app_.anisotropic = i, live = true;
          ImGui::EndDisabled();
          tag(("graphics.anisotropic." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
      ImGui::EndDisabled();
      if (most <= 1) inline_hint("not offered by this graphics driver");
    }
    row("Shadow quality",
        "the machines' shadows: normal follows the internal resolution, high and very high draw them with 2x and 4x "
        "the pixels (sharper edges; also story chapter 2's boulders); a little more video memory");
    {
      static const char* names[] = {"Normal (follows the internal resolution)", "High (2x)", "Very high (4x)"};
      const int cur = std::clamp(app_.shadow_quality, 0, 2);
      ImGui::SetNextItemWidth(W(460));  // (its long choices)
      const bool open = ImGui::BeginCombo("##shadow_quality", names[cur]);
      tag("graphics.shadow_quality");
      if (open) {
        for (int i = 0; i < 3; i++) {
          if (ImGui::Selectable(names[i], i == cur)) app_.shadow_quality = i, live = true;
          tag(("graphics.shadow_quality." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Colour and effects");
  if (begin_form("##colour")) {
    row("Brightness",
        "the picture in the window brighter or darker (black and white stay); screenshots and frame dumps stay as "
        "the game draws");
    {
      char format[32];
      std::snprintf(format, sizeof format, "%s", app_.brightness == 0 ? "As the game" : "%+d");
      ImGui::SetNextItemWidth(W(320));
      if (ImGui::SliderInt("##brightness", &app_.brightness, -50, 50, format)) {
        app_.brightness = std::clamp((int)std::lround(app_.brightness / 5.0) * 5, -50, 50);  // (steps of 5)
        live = true;
      }
      tag("graphics.brightness");
      see_through_ = see_through_ || (ImGui::IsItemActive() && env_.game_running);
    }
    row("Console colours",
        "the GameCube's 6-bit colours with its dithering (a fine pattern instead of smooth gradients). An "
        "approximation: applied once to the finished picture, so see-through layers band a little less than on a "
        "GameCube");
    {
      static const char* names[] = {"Off (smooth)", "6-bit with dithering, as the console"};
      const int cur = std::clamp(app_.console_colour, 0, 1);
      ImGui::SetNextItemWidth(W(460));  // (its long choices)
      const bool open = ImGui::BeginCombo("##console_colour", names[cur]);
      tag("graphics.console_colour");
      if (open) {
        for (int i = 0; i < 2; i++) {
          if (ImGui::Selectable(names[i], i == cur)) app_.console_colour = i, live = true;
          tag(("graphics.console_colour." + std::to_string(i)).c_str());
        }
        ImGui::EndCombo();
      }
    }
    ImGui::EndTable();
  }
  if (live) live_changed(before);
}

// ---- Audio
// -------------------------------------------------------------------------------------------------------------

void SettingsUi::page_audio() {
  const Settings before = app_;
  ImGui::SeparatorText("Sound");
  if (begin_form("##audio")) {
    row("Volume");
    ImGui::SetNextItemWidth(W(360));
    if (ImGui::SliderInt("##volume", &app_.volume, 0, 100, "%d %%")) live_changed(before);
    tag("audio.volume");
    row("Output device", "the sound card the game plays on");
    {
      std::vector<std::string> devices = fzgx::port::audio::output_devices();
      const std::string preview = app_.audio_device.empty() ? "The system's default device" : app_.audio_device;
      ImGui::SetNextItemWidth(W(360));
      const bool open = ImGui::BeginCombo("##device", preview.c_str());
      tag("audio.device");  // the combo itself (scripts click it, then an item: .default, or .1, .2, ... of the list)
      if (open) {
        if (ImGui::Selectable("The system's default device", app_.audio_device.empty())) {
          app_.audio_device.clear();
          live_changed(before);
        }
        tag("audio.device.default");
        for (size_t i = 0; i < devices.size(); i++) {
          if (ImGui::Selectable(devices[i].c_str(), devices[i] == app_.audio_device)) {
            app_.audio_device = devices[i];
            live_changed(before);
          }
          tag(("audio.device." + std::to_string(i + 1)).c_str());
        }
        ImGui::EndCombo();
      }
      const std::string notice = audio_device_notice();
      if (!notice.empty()) ImGui::TextColored(kWarn, "%s", notice.c_str());
    }
    row("Latency",
        "how far ahead the sound is prepared: less = the sound follows the game sooner, more = no gaps "
        "on a busy computer");
    ImGui::SetNextItemWidth(W(360));
    if (ImGui::SliderInt("##latency", &app_.audio_latency_ms, 20, 250, "%d ms")) live_changed(before);
    ImGui::EndTable();
  }
  hint("The game's own sound options (stereo / mono, music and effect levels) are in its Options menu.");
}

std::string SettingsUi::audio_device_notice() const {
  if (app_.audio_device.empty() || !env_.window) return "";
  // in the game: where the stream really plays (it follows the devices that come and go: audio_port.h
  // check_output_device); nothing when it plays on the chosen device, or without a stream (--null-audio)
  if (env_.game_running) {
    using fzgx::port::audio::OutputRoute;
    switch (fzgx::port::audio::output_route()) {
      case OutputRoute::default_instead:
        return "Not connected now: the default device plays instead.";
      case OutputRoute::default_open_failed:
        return "It could not be opened: the default device plays instead.";
      case OutputRoute::silent:
        return "Not connected now, and no other device can be opened: no sound.";
      default:
        return "";
    }
  }
  // the launcher (no stream yet): the game starts on the default device when the chosen one is not in the list, and
  // moves to it when it is connected
  const std::vector<std::string> devices = fzgx::port::audio::output_devices();
  if (std::find(devices.begin(), devices.end(), app_.audio_device) == devices.end())
    return "Not connected now: the default device plays instead.";
  return "";
}

// ---- Saves
// ---------------------------------------------------------------------------------------------------------------

void SettingsUi::page_saves() {
  ImGui::SeparatorText("Memory cards");
  hint(
      "Each memory card is a folder of standard .gci save files. A folder that does not exist yet becomes a new, "
      "empty card when the game first uses it.");
  if (begin_form("##cards")) {
    for (int chan = 0; chan < 2; chan++) {
      row(chan == 0 ? "Slot A" : "Slot B", "a folder (relative to the save folder, or anywhere), or empty");
      ImGui::PushID(chan);
      std::string& slot = slots_.slot[chan];
      bool empty = storage::lower(storage::trim(slot)) == "none" || storage::trim(slot).empty();
      const float bw = 110.0f * S();
      ImGui::BeginDisabled(empty);
      std::string shown = empty ? std::string() : slot;
      if (input_string("##slot", shown,
                       ImGui::GetContentRegionAvail().x - bw - 140.0f * S() - 2 * ImGui::GetStyle().ItemSpacing.x))
        slot = shown;
      ImGui::SameLine();
      ImGui::BeginDisabled(!env_.window);
      if (ImGui::Button("Browse...", ImVec2(bw, 0)))
        open_dialog(chan == 0 ? kDialogSlotA : kDialogSlotB, true, program_dir_relative(env_.save_dir, slot));
      ImGui::EndDisabled();
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Checkbox("No card", &empty)) slot = empty ? "none" : (chan == 0 ? "card_a" : "card_b");
      tag(chan == 0 ? "saves.slot_a.no_card" : "saves.slot_b.no_card");  // (development scripts: launcher.h "click")
      if (!empty) {
        const std::string full = program_dir_relative(env_.save_dir, slot);
        if (folder_exists(full))
          hint(full.c_str());
        else
          ImGui::TextColored(kWarn, "New card (created at the first save): %s", full.c_str());
      }
      ImGui::PopID();
    }
    row("Size of new cards");
    {
      static const int sizes[] = {4, 8, 16, 32, 64, 128};
      static const char* names[] = {"59 blocks (4 Mbit)",   "123 blocks (8 Mbit)",   "251 blocks (16 Mbit)",
                                    "507 blocks (32 Mbit)", "1019 blocks (64 Mbit)", "2043 blocks (128 Mbit)"};
      int cur = 2;
      for (int i = 0; i < 6; i++)
        if (sizes[i] == slots_.new_card_size_mbit) cur = i;
      ImGui::SetNextItemWidth(W(280));
      if (ImGui::Combo("##newsize", &cur, names, 6)) slots_.new_card_size_mbit = sizes[cur];
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Backups");
  if (begin_form("##backups")) {
    row("Earlier versions kept",
        "of every save, in the folder \"backups\"; a damaged save is replaced by its newest "
        "intact version");
    ImGui::SetNextItemWidth(W(280));
    ImGui::SliderInt("##backups", &slots_.backup_count, 0, 20, slots_.backup_count == 0 ? "none" : "%d");
    row("Restore a save");
    ImGui::BeginDisabled(busy() || env_.game_running || !env_.window);
    if (ImGui::Button("Restore an earlier version...")) start_restore_walk();
    ImGui::EndDisabled();
    if (restore_ && !restore_is_import_)
      ImGui::TextColored(kWarn, "The restore runs in its own windows; the launcher waits for it.");
    else
      hint(env_.game_running ? "Possible only while the game is closed." : "Puts an earlier version of a save back.");
    row("Save folder");
    if (ImGui::Button("Open##savefolder")) open_folder(env_.save_dir);
    ImGui::EndTable();
  }
  ImGui::SeparatorText("GameCube / Dolphin saves");
  if (begin_form("##import")) {
    // the save import (experimental): its own process, ProjectZero --import-save (save_notices.h run_import_saves)
    row("Import saves",
        "Saves of the US version of F-Zero GX made on a GameCube or in Dolphin, as single .gci files, onto the "
        "memory card in Slot A");
    const std::string slot_a = storage::lower(storage::trim(slots_.slot[0]));
    const bool no_card_a = slot_a.empty() || slot_a == "none";
    ImGui::BeginDisabled(busy() || env_.game_running || !env_.window || no_card_a);
    if (ImGui::Button("Import .gci files...")) open_dialog(kDialogImport, false, "");
    ImGui::EndDisabled();
    tag("saves.import");  // (development scripts: launcher.h "click")
    ui::item_tooltip(
        "Experimental. Choose one or more .gci files of a GameCube or Dolphin (game data, garage, emblems, ghosts, "
        "replays of the US version): they are converted for Project Zero and put on the memory card in Slot A. It "
        "asks before it replaces a save, and a save it replaces is kept as a backup. A whole memory card file must "
        "be exported as .gci files first (for example with Dolphin's Memory Card Manager).");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kWarn, "(experimental)");
    if (restore_ && restore_is_import_)
      ImGui::TextColored(kWarn, "The import runs in its own windows; the launcher waits for it.");
    else
      hint(env_.game_running ? "Possible only while the game is closed."
           : no_card_a       ? "Choose a folder for Slot A first."
                             : "Game data, garage, emblems, ghosts and replays from a GameCube or Dolphin (.gci "
                               "files) onto memory card A. A save it replaces is kept as a backup.");
    ImGui::EndTable();
  }
}

void SettingsUi::start_restore_walk() {
  if (restore_ || env_.program.empty()) return;
  std::string error;
  if (!save_all(error)) {  // the walk reads memcard.ini
    set_status(error, true);
    return;
  }
  const std::string data = data_dir();
  const char* args[] = {
      env_.program.c_str(), "--restore-saves", "--save", env_.save_dir.c_str(), "--data", data.c_str(), nullptr};
  restore_ = SDL_CreateProcess(args, false);
  restore_is_import_ = false;
  if (!restore_) set_status(std::string("Could not start the restore: ") + SDL_GetError(), true);
}

void SettingsUi::start_import(const std::vector<std::string>& files) {
  if (files.empty() || restore_ || env_.program.empty()) return;  // (no file chosen: the dialog was cancelled)
  std::string error;
  if (!save_all(error)) {  // the import reads memcard.ini (the card in Slot A)
    set_status(error, true);
    return;
  }
  const std::string data = data_dir();
  std::vector<const char*> args = {env_.program.c_str()};
  for (const std::string& f : files) {
    args.push_back("--import-save");
    args.push_back(f.c_str());
  }
  for (const char* a : {"--save", env_.save_dir.c_str(), "--data", data.c_str()}) args.push_back(a);
  args.push_back(nullptr);
  restore_ = SDL_CreateProcess(args.data(), false);
  restore_is_import_ = true;
  if (!restore_) set_status(std::string("Could not start the import: ") + SDL_GetError(), true);
}

// ---- Diagnostics
// ---------------------------------------------------------------------------------------------------------

void SettingsUi::open_folder(const std::string& path) {
  if (!env_.window || path.empty()) return;
  std::error_code ec;
  fs::create_directories(storage::from_utf8(path), ec);
  std::string url = "file:///";
  for (char c : storage::to_utf8(fs::absolute(storage::from_utf8(path), ec))) {
    if (c == '\\')
      url += '/';
    else if (c == ' ')
      url += "%20";
    else
      url += c;
  }
  if (!SDL_OpenURL(url.c_str())) set_status(std::string("Could not open the folder: ") + SDL_GetError(), true);
}

void SettingsUi::page_diagnostics() {
  const std::string logs = storage::to_utf8(storage::from_utf8(env_.save_dir) / "logs");
  const std::string reports = storage::to_utf8(storage::from_utf8(env_.save_dir) / "reports");
  ImGui::SeparatorText("When something goes wrong");
  hint(
      "Every run writes a session log. A problem report keeps the last 30 seconds of pictures and sound, the "
      "controllers' input, the game's state, the log, the settings and the memory cards: attach its folder to a bug "
      "report. Crashes and hangs write such a report by themselves.");
  if (begin_form("##diag")) {
    row("Session logs");
    ImGui::TextWrapped("%s", logs.c_str());
    if (ImGui::Button("Open##logs")) open_folder(logs);
    row("Problem reports");
    ImGui::TextWrapped("%s", reports.c_str());
    if (ImGui::Button("Open##reports")) open_folder(reports);
    row("Problem report key");
    ImGui::TextWrapped("%s during the game (change it on the Hotkeys page)",
                       settings::key_name(app_.key_report).c_str());
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Stalls");
  hint(
      "When the game stops for a moment, the session log gets a line that says what the game waited for, and how "
      "busy the PC was meanwhile.");
  if (begin_form("##stalls")) {
    const Settings before = app_;
    row("Name other programs",
        "Off by default. On: a stall's line in the session log names the 5 other programs on this PC that used the "
        "most CPU during it (for example a browser or an antivirus scan), which helps find what slowed the game down. "
        "The session log is part of every problem report you send. Off: only the whole PC's CPU use is logged, and "
        "parts of other programs inside the game (an overlay's, for example) are not named on its stacks. Off "
        "applies from then on: lines logged before keep their names. Crash and hang reports always list the modules "
        "loaded in the game (needed to find a crash).");
    const bool changed = ImGui::Checkbox("In stall lines##name_other_programs", &app_.name_other_programs);
    ui::item_tooltip(
        "Logged when on: the program names (for example \"chrome 12 %\"), never window titles, files or what the "
        "programs do.");
    tag("diagnostics.name_other_programs");
    ImGui::EndTable();
    if (changed) live_changed(before);
  }
}

// ---- Hotkeys
// ---------------------------------------------------------------------------------------------------------------

void SettingsUi::page_hotkeys() {
  const Settings before = app_;
  ImGui::SeparatorText("Keys");
  hint("Click a key and press the new one (Escape: cancel, Delete: no key). These keys are not given to the game.");
  struct Hotkey {
    const char* label;
    int Settings::* key;
    const char* tag;
  };
  static const Hotkey keys[] = {{"In-game menu", &Settings::key_menu, "hotkeys.menu"},
                                {"Fullscreen / window", &Settings::key_fullscreen, "hotkeys.fullscreen"},
                                {"Problem report", &Settings::key_report, "hotkeys.report"},
                                {"Frame-rate counter", &Settings::key_fps_counter, "hotkeys.fps_counter"}};
  if (begin_form("##hotkeys")) {
    for (const Hotkey& k : keys) {
      row(k.label);
      const std::string name = settings::key_name(app_.*k.key);
      if (ImGui::Button((name + "##" + k.tag).c_str(), ImVec2(200.0f * S(), 0)))
        start_hotkey_capture(&(app_.*k.key), std::string("New key for: ") + k.label);
      tag(k.tag);
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Gamepad");
  if (begin_form("##hotpad")) {
    row("In-game menu", "how a player with a gamepad opens the in-game menu");
    static const char* names[] = {"Back + Start (hold Back, press Start)", "The Guide (Home) button", "None"};
    ImGui::SetNextItemWidth(W(420));
    ImGui::Combo("##menu_pad", &app_.menu_pad_combo, names, 3);
    ImGui::EndTable();
  }
  hint("Back is View on Xbox, Select / Share on PlayStation and Minus on Nintendo gamepads.");
  if (app_.key_menu != before.key_menu || app_.key_fullscreen != before.key_fullscreen ||
      app_.key_report != before.key_report || app_.key_fps_counter != before.key_fps_counter ||
      app_.menu_pad_combo != before.menu_pad_combo)
    live_changed(before);
}

// ---- About
// -------------------------------------------------------------------------------------------------------------------

void SettingsUi::page_about() {
  ImGui::SeparatorText("Project Zero");
  ImGui::Text("Version %s", fzgx_version);
  ImGui::TextUnformatted("Copyright (C) 2026 FZGX-Project");
  ImGui::TextWrapped("Source code of this version (GNU General Public License, version 2): %s", FZGX_SOURCE_LINK);
  hint(
      "A decompilation of F-Zero GX (GameCube, USA) rebuilt as a native program: the game's own code in C on a native "
      "platform layer, not an emulator. Pictures, models, sounds, music, movies, courses and the game's long texts "
      "(pilot biographies, story and interview texts) are read from your own disc. The program itself contains the "
      "game's menu texts and number tables, as decompiled code.");
  ImGui::SeparatorText("Licences");
  ImGui::TextWrapped(
      "This program: GNU General Public License, version 2 (licenses\\%s). A play folder has the licence texts of "
      "the program and of the parts below in its folder \"licenses\" (rest the mouse on a part for its file).",
      kProgramLicenseFile);
  // the rows of licenses_table.h: the same table the play folder's licence files are checked against
  if (ImGui::BeginTable("##licenses", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Part");
    ImGui::TableSetupColumn("Used for");
    ImGui::TableSetupColumn("Licence");
    ImGui::TableHeadersRow();
    for (const LicenseRow& r : kLicenses) {
#ifdef __APPLE__
      // macOS: the toolchain's rows are of parts only the Windows and Linux programs have (licenses_table.h)
      if (std::strcmp(r.source, "toolchain") == 0) continue;
#endif
      ImGui::TableNextRow();
      const char* cells[3] = {r.part, r.used_for, r.license};
      for (int c = 0; c < 3; c++) {
        ImGui::TableSetColumnIndex(c);
        ImGui::TextWrapped("%s", cells[c]);
        if (c == 0) ui::item_tooltip((std::string("licenses\\") + r.file).c_str());
      }
    }
#ifdef __APPLE__
    // macOS: MoltenVK, which comes with the program (licenses_table.h kMoltenVkLicense)
    ImGui::TableNextRow();
    const char* moltenvk[3] = {kMoltenVkLicense.part, kMoltenVkLicense.used_for, kMoltenVkLicense.license};
    for (int c = 0; c < 3; c++) {
      ImGui::TableSetColumnIndex(c);
      ImGui::TextWrapped("%s", moltenvk[c]);
    }
#endif
    ImGui::EndTable();
  }
  hint("F-Zero GX is a trademark of Nintendo. This project is not affiliated with Nintendo or SEGA.");
}

// ---- the window
// ----------------------------------------------------------------------------------------------------------------

#if defined(__linux__) || defined(__APPLE__)
// Room kept below the display's usable area for the window's title bar and frame (the window manager draws them
// outside the size SDL sets).
constexpr int kWindowFrameAllowance = 48;

// Linux, macOS: sets the window to the settings' size, or smaller with the same shape when that size does not fit the
// display's usable area (the Steam Deck's screen is 1280 x 800, the default window 1280 x 960): the whole window
// shows. The setting keeps its value.
static void set_window_size_on_display(SDL_Window* window, SDL_DisplayID display, int width, int height) {
  SDL_Rect usable = {};
  if (SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > kWindowFrameAllowance) {
    const double fit = std::min((double)usable.w / width, (double)(usable.h - kWindowFrameAllowance) / height);
    if (fit < 1.0) {
      width = (int)(width * fit);
      height = (int)(height * fit);
    }
  }
  SDL_SetWindowSize(window, width, height);
}
#endif

void apply_window(SDL_Window* window, const Settings& s) {
  if (!window) return;
  int count = 0;
  SDL_DisplayID* ids = SDL_GetDisplays(&count);
  const SDL_DisplayID display = ids && s.display >= 0 && s.display < count ? ids[s.display] : SDL_GetPrimaryDisplay();
  SDL_free(ids);
  const int centered = (int)SDL_WINDOWPOS_CENTERED_DISPLAY(display);
  switch (s.window_mode) {
    case settings::kFullscreen: {
      const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(display);
      SDL_SetWindowPosition(window, centered, centered);
      SDL_SetWindowFullscreenMode(window, mode);  // the display's own mode (exclusive)
      SDL_SetWindowFullscreen(window, true);
      break;
    }
    case settings::kBorderless:
      SDL_SetWindowPosition(window, centered, centered);
      SDL_SetWindowFullscreenMode(window, nullptr);  // a window covering the display
      SDL_SetWindowFullscreen(window, true);
      break;
    default:
      SDL_SetWindowFullscreen(window, false);
#if defined(__linux__) || defined(__APPLE__)
      set_window_size_on_display(window, display, s.window_width, s.window_height);
#else
      SDL_SetWindowSize(window, s.window_width, s.window_height);
#endif
      SDL_SetWindowPosition(window, centered, centered);
      break;
  }
}

namespace {
std::function<void(const Settings&)> g_frame_rate_hook;
// "auto" was chosen while the window was not wider than 16:9: the game's Wide Screen option is asked for once, when the
// window first becomes wider (apply_aspect). In a player's run the arm is part of the kept request: it is noted as
// pending, so the next start arms it again, until the window becomes wider, the
// request ends (wide_screen_request_frame: game data with Wide Screen loaded, or the player left OPTIONS > Screen Mode
// with Normal) or an aspect ratio other than "auto" is chosen.
bool g_wide_screen_armed = false;

// The Wide Screen request kept in settings.ini until the game has saved it (wide_screen_request_setup).
// Used on the game thread (the presenter, the in-game menu, window events) and by main.cpp before the game
// starts, never at the same time.
struct WideRequest {
  bool active = false;              // a player's run: set up with its settings file
  std::string path;                 // <save>/settings.ini
  bool pending = false;             // its [graphics] wide_screen_request
  settings::WideScreenWatch watch;  // when the request ends
} g_wide;

// Notes the request in settings.ini (pending) or forgets it; `why` goes to the session log.
void set_wide_request(bool pending, const char* why) {
  if (!g_wide.active || g_wide.pending == pending) return;
  g_wide.pending = pending;
  if (!settings::save_wide_screen_request(g_wide.path, pending))
    std::fprintf(stderr, "aspect: could not write %s\n", g_wide.path.c_str());
  std::printf("aspect: %s\n", why);
  std::fflush(stdout);
}

bool window_fields_differ(const Settings& a, const Settings& b) {
  return a.window_mode != b.window_mode || a.window_width != b.window_width || a.window_height != b.window_height ||
         a.display != b.display;
}
}  // namespace

void set_frame_rate_hook(std::function<void(const Settings&)> hook) { g_frame_rate_hook = std::move(hook); }

void apply_frame_rate(const Settings& s) {
  if (g_frame_rate_hook) g_frame_rate_hook(s);
}

void apply_aspect(SDL_Window* window, const Settings& s, bool chosen) {
  int w = 0, h = 0;
  if (window) SDL_GetWindowSizeInPixels(window, &w, &h);
  const float target = settings::target_aspect(s.aspect_ratio, w, h);
  fzgx::port::vi::set_target_aspect(target);
  fzgx::port::vi::set_hud_spread(settings::hud_spread_of(s.hud_position));
  // The game's own Wide Screen option (docs/WIDESCREEN.md "The game's Wide Screen option"): the widening needs it, so
  // choosing a wider aspect ratio asks the game to switch it on (at its next menu). Only the choice asks, once: the
  // start of a run with the setting unchanged, a window resize or a toggle of fullscreen do not, so a player who then
  // sets the game back to Normal (4:3) in its options keeps 4:3 (the game's own setting wins). "auto" chosen while
  // the window is not wider than 16:9 asks when the window first becomes wider (in a player's run also in a later
  // start: the arm is kept with the request).
  if (chosen) g_wide_screen_armed = !(target > 0.0f) && settings::aspect_value(s.aspect_ratio) == -2.0f;
  const bool ask = target > 0.0f && (chosen || g_wide_screen_armed);
  if (ask) {
    g_wide_screen_armed = false;
    fzgx::port::vi::request_wide_screen();
  }
  // In a player's run the request is kept in settings.ini until the game has saved its Wide Screen option on
  // (a new memory card saves the game data before the game takes the request): a choice that asks (or
  // arms "auto") notes it, a choice that does not (16:9, 4:3, "game") forgets it.
  if (chosen || ask) {
    const bool pending = ask || g_wide_screen_armed;
    set_wide_request(pending, pending ? "the game's Wide Screen option is asked for (kept in settings.ini until the "
                                        "game has saved it on)"
                                      : "the Wide Screen request is dropped (the aspect ratio chosen is not wider "
                                        "than 16:9)");
  }
}

void wide_screen_request_setup(const std::string& save_dir) {
  g_wide.active = !save_dir.empty();
  g_wide.path = settings::file_path(save_dir);
  settings::Settings s;
  settings::load(g_wide.path, s);
  g_wide.pending = g_wide.active && s.wide_screen_request == settings::kWideRequestPending;
  g_wide.watch = settings::WideScreenWatch{};
  if (g_wide.pending) {
    std::printf("aspect: the Wide Screen request of an earlier start is still pending (the game has not saved its "
                "Wide Screen option on yet)\n");
    std::fflush(stdout);
  }
}

bool wide_screen_request_pending() { return g_wide.active && g_wide.pending; }

void wide_screen_request_frame() {
  if (!g_wide.active) return;
  WideScreenGameState state;
  wide_screen_game_state(&state);
  settings::WideScreenGame now;
  now.data_mode = state.data_mode;
  now.save_time = state.save_time;
  now.screen_mode = state.screen_mode;
  now.screen_mode_page = state.screen_mode_page != 0;
  const settings::WideScreenWatch::Result r = g_wide.watch.frame(now);
  if (!g_wide.pending || r == settings::WideScreenWatch::kNone) return;
  if (r == settings::WideScreenWatch::kLoaded) {
    std::printf(
        "aspect: the game data's screen mode went back to Normal outside OPTIONS > Screen Mode (game "
        "data loaded from a memory card): no choice of the player, the request stays (asked again at the "
        "next start)\n");
    std::fflush(stdout);
    return;
  }
  // an "auto" still waiting for a wider window ends with the request (it stays armed across starts until then)
  g_wide_screen_armed = false;
  set_wide_request(false, r == settings::WideScreenWatch::kSaved
                              ? "the game data has its Wide Screen option on (loaded from the card, or a new game "
                                "file made with it): the request is done"
                              : "the player left OPTIONS > Screen Mode with Normal (4:3): the request is dropped (the "
                                "game's own setting wins)");
}

namespace {
// The settings apply_picture_options gives the renderer (0.4.0, and the 0.3.0 window's stretch and filter).
bool picture_options_differ(const Settings& b, const Settings& a) {
  return b.stretch != a.stretch || b.linear_filter != a.linear_filter || b.scaling_filter != a.scaling_filter ||
         b.sharpening != a.sharpening || b.brightness != a.brightness || b.texture_filter != a.texture_filter ||
         b.texture_sharpness != a.texture_sharpness || b.anisotropic != a.anisotropic ||
         b.shadow_quality != a.shadow_quality || b.console_colour != a.console_colour;
}
}  // namespace

void apply_picture_options(const Settings& s) {
  render::Presentation p;
  p.stretch = s.stretch;
  const int mode = settings::scaling_mode(s);
  p.filter = mode == settings::kScalingSharp  ? render::ScaleFilter::Nearest
             : mode == settings::kScalingArea ? render::ScaleFilter::Area
                                              : render::ScaleFilter::Bilinear;
  p.sharpen_pct = s.sharpening;
  p.brightness = s.brightness;
  render::set_presentation(p);
  render::TextureOptions t;
  t.filter = s.texture_filter == settings::kTexFilterNearest    ? render::TexFilter::Nearest
             : s.texture_filter == settings::kTexFilterBilinear ? render::TexFilter::Bilinear
                                                                : render::TexFilter::Game;
  t.sharpness_q = s.texture_sharpness;
  t.aniso = settings::aniso_count(s.anisotropic);
  render::set_texture_options(t);
  const int mult = settings::shadow_scale(s.shadow_quality);
  if (mult != render::shadow_quality()) {
    render::set_shadow_quality(mult);
    car_port_shadows_redraw();  // the shadows of the race being played (none before a race)
  }
  render::set_console_colour(s.console_colour == settings::kConsoleColourOn ? 1 : 0);
}

void apply_live(SDL_Window* window, const Settings& b, const Settings& a) {
  if (window && window_fields_differ(b, a)) apply_window(window, a);
  if (b.vsync != a.vsync) render::set_vsync(a.vsync);
  if (b.internal_scale != a.internal_scale) render::set_internal_scale(a.internal_scale);
  if (picture_options_differ(b, a)) apply_picture_options(a);
  if (b.edge_smoothing != a.edge_smoothing)
    render::set_edge_smoothing(settings::edge_samples(a.edge_smoothing), settings::edge_sample_shading(a.edge_smoothing));
  if (b.post_smoothing != a.post_smoothing) render::set_post_smoothing((render::PostAA)a.post_smoothing);
  if (b.volume != a.volume) fzgx::port::audio::set_volume((float)a.volume / 100.0f);
  if (b.audio_device != a.audio_device) fzgx::port::audio::set_output_device(a.audio_device);
  if (b.audio_latency_ms != a.audio_latency_ms) fzgx::port::audio::set_output_latency_ms(a.audio_latency_ms);
  if (b.aspect_ratio != a.aspect_ratio || b.hud_position != a.hud_position || window_fields_differ(b, a))
    apply_aspect(window, a, b.aspect_ratio != a.aspect_ratio);
  if (b.frame_rate != a.frame_rate || b.frame_rate_limit != a.frame_rate_limit || b.vsync != a.vsync)
    apply_frame_rate(a);
  if (b.key_report != a.key_report) diag::set_report_key(a.key_report);
  if (b.name_other_programs != a.name_other_programs) stall::set_name_other_programs(a.name_other_programs);
  // older gamepads: SDL's gamepads start again with DirectInput on / off (the input thread stopped meanwhile; the
  // gamepads keep their ids and controllers; pad/host_gamepads.h set_directinput)
  if (b.older_gamepads != a.older_gamepads) pad::host::set_directinput(a.older_gamepads);
  if (b.fps_counter != a.fps_counter || b.fps_counter_detail != a.fps_counter_detail ||
      b.fps_counter_corner != a.fps_counter_corner || b.key_fps_counter != a.key_fps_counter)
    fps_counter_apply(a);  // the frame-rate counter (fps_counter.h)
}

}  // namespace fzgx::app::ui
