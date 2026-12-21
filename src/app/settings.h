// The player's settings of the application (docs/SETTINGS.md): one model of every setting with its default, its
// validation, the readable file <save>/settings.ini, and for each setting whether a change applies at once ("live")
// or at the next start ("restart"). The controllers (<save>/input.ini, pad::Settings) and the memory card slots
// (<save>/memcard.ini, card::SlotSettings) keep their own files, which the platform layer reads; the launcher and the
// in-game menu edit all three.
//
// Headless and scripted runs (--headless, --input, --frames) never read this file: tests depend only on their command
// line. A file written by a newer program keeps the keys this one does not know (they are written back unchanged).
#pragma once

#include <SDL3/SDL_scancode.h>

#include <cstdint>
#include <string>
#include <vector>

namespace fzgx::app::settings {

constexpr int kVersion = 3;  // the file format's version (the "version" key of [general]); 2: hud_position;
                             // 3: name_other_programs opt-in (1.0.1)

enum class Apply : uint8_t {
  Live,     // applies at once (the window, the picture, the sound, the controllers while the game runs)
  Restart,  // applies at the next start of the program (the graphics backend, the game data)
};

// Choices stored as names in the file (the field table's `names`, same order).
enum Backend : int { kBackendVulkan, kBackendOpenGL };                 // "vulkan" (the default), "opengl" (4.1 core)
enum WindowMode : int { kWindowed, kFullscreen, kBorderless };         // "windowed", "fullscreen", "borderless"
enum FrameRate : int { kFrameRateFixed60, kFrameRateUnlocked };        // "fixed60", "unlocked" (the frame-rate work)
enum MenuPadCombo : int { kComboBackStart, kComboGuide, kComboNone };  // "back+start", "guide", "none"
enum HudPosition : int { kHudCentered, kHudEdges };                    // "centered", "edges" (docs/WIDESCREEN.md)
enum FpsDetail : int { kFpsOnly, kFpsDetails };                        // "fps", "details" (the frame-rate counter)
enum Corner : int { kTopLeft, kTopRight, kBottomLeft, kBottomRight };  // "top-left", "top-right", ...
enum WideScreenRequest : int { kWideRequestNone, kWideRequestPending };  // "none", "pending" (docs/WIDESCREEN.md)
// [game] when_not_in_front (docs/SETTINGS.md "When the game window is not in front"): "keep_running" (the game goes on
// behind other windows and while minimized, as it always did) or "pause" (it waits, paused as the in-game menu pauses
// it, until its window is in front again; ui/game_menu.h).
enum WhenNotInFront : int { kKeepRunning, kPauseNotInFront };
// Pause applies only to a player's window that is shown: nullptr when it applies to a run, else why not, in the order
// the run is checked - "headless (no window)", "a scripted run" (--input, --frames), "a window nobody sees"
// (FZGX_HIDDEN_WINDOW, the launcher's test mode). (main.cpp; ui/game_menu.h GameMenuSetup::focus_pause)
const char* not_in_front_pause_off(bool window, bool scripted, bool unattended);
// Edge smoothing (docs/SETTINGS.md "Anti-aliasing"): "off", "msaa2", "msaa4", "msaa8" (multisampling), "ssaa2", "ssaa4",
// "ssaa8" (supersampling: every sample shaded); post-process smoothing: "off", "fxaa", "smaa".
enum EdgeSmoothing : int { kEdgeOff, kEdgeMsaa2, kEdgeMsaa4, kEdgeMsaa8, kEdgeSsaa2, kEdgeSsaa4, kEdgeSsaa8 };
enum PostSmoothing : int { kPostOff, kPostFxaa, kPostSmaa };
int edge_samples(int edge_smoothing);         // 1 (off), 2, 4 or 8
bool edge_sample_shading(int edge_smoothing);  // the supersampling choices
// The other graphics options (0.4.0; docs/SETTINGS.md "Graphics"; every one off or "as the game asks" by default, which
// draws the pictures of 0.3.0 byte for byte):
// [graphics] scaling_filter: how the picture is scaled into the window when smooth_scaling = 1: "bilinear" (as before)
// or "area" (each window pixel the average of the picture pixels it covers: even with a big change of size).
enum ScalingFilter : int { kScaleBilinear, kScaleArea };
// "Scaling into the window" as the launcher shows it (smooth_scaling and scaling_filter together): smooth (bilinear),
// smooth and even (area), sharp (nearest pixel); the command line's --scaling smooth|area|sharp.
enum ScalingMode : int { kScalingSmooth, kScalingArea, kScalingSharp };
// texture_filter (the 3D world's textures): "game" (as the game asks: trilinear on its textures with detail levels),
// "bilinear" (the detail levels not blended), "nearest" (pixelated up close).
enum TextureFilter : int { kTexFilterGame, kTexFilterBilinear, kTexFilterNearest };
// anisotropic: "game" (as the game asks: 4x on its track surfaces), "1x" (off), "2x", "4x", "8x", "16x".
enum Anisotropic : int { kAnisoGame, kAniso1x, kAniso2x, kAniso4x, kAniso8x, kAniso16x };
// shadow_quality (the machines' shadows): "normal" (follows the internal resolution), "high" (2x), "very_high" (4x).
enum ShadowQuality : int { kShadowNormal, kShadowHigh, kShadowVeryHigh };
// console_colour: "off" (smooth: 8 bits a channel) or "on" (6 bits a channel with the console's dithering).
enum ConsoleColour : int { kConsoleColourOff, kConsoleColourOn };
int aniso_count(int anisotropic);        // 0 (as the game asks), 1, 2, 4, 8 or 16
int shadow_scale(int shadow_quality);    // 1 (normal), 2 or 4

struct Settings {
  int version = kVersion;
  // [launcher]
  bool show_launcher = true;  // the launcher opens at every start (--launcher / --no-launcher decide for one run)
  // [game]
  std::string disc;      // the disc image the data was extracted from (UTF-8; the launcher's Game page)
  std::string data_dir;  // the extracted game data; "" = the folder "data" next to the program
  // the game's window not in front (or minimized): the game keeps running, or it pauses (WhenNotInFront)
  int when_not_in_front = kKeepRunning;
  // [graphics]
  int backend = kBackendVulkan;
  int window_mode = kWindowed;
  int window_width = 1280, window_height = 960;  // the window's size in windowed mode (pixels)
  int display = 0;                               // the display (0 = the primary one; else its place in the list)
  int internal_scale = 2;                        // internal resolution: N x 640x480, 0 = automatic (window height)
  bool vsync = true;
  bool linear_filter = true;           // the picture scaled into the window smoothly (false: sharp, nearest pixel)
  int scaling_filter = kScaleBilinear;  // ... smoothly: bilinear, or area (even); see scaling_mode()
  bool stretch = false;                // the picture fills the window (false: its aspect is kept, with black bars)
  int edge_smoothing = kEdgeOff;       // anti-aliasing of the 3D models' edges (MSAA / supersampling)
  int post_smoothing = kPostOff;       // anti-aliasing of the finished picture (FXAA / SMAA)
  int sharpening = 0;                  // sharpening of the picture in the window, 0 (off) .. 100 %
  int texture_filter = kTexFilterGame;  // the 3D world's textures: as the game asks, bilinear or nearest
  int texture_sharpness = 0;           // the textures' detail level in quarter levels: -8 (softer) .. 8 (sharper)
  int anisotropic = kAnisoGame;        // anisotropic filtering: as the game asks, or forced 1x .. 16x
  int shadow_quality = kShadowNormal;  // the machines' shadows: normal, 2x or 4x
  int brightness = 0;                  // the picture in the window: -50 (darker) .. 50 (brighter), 0 = as the game
  int console_colour = kConsoleColourOff;  // the console's 6-bit colours with dithering (an approximation)
  std::string aspect_ratio = "game";   // "game" (4:3 / 16:9 as the game says), "auto", "21:9", "32:9", "W:H", a number
  int hud_position = kHudCentered;     // the race HUD with a wider aspect: the 16:9 layout in the middle / the edges
  // The program's own note, not a choice (save() keeps the file's value; save_wide_screen_request writes it): an aspect
  // ratio wider than 16:9 was chosen and the game has not saved its own Wide Screen option on yet, so the next start
  // asks the game again (ui/settings_ui.h wide_screen_request_setup; docs/WIDESCREEN.md "The game's Wide Screen
  // option").
  int wide_screen_request = kWideRequestNone;
  int frame_rate = kFrameRateFixed60;  // presentation rate (the game itself always steps at 60 Hz)
  int frame_rate_limit = 0;            // with kFrameRateUnlocked: pictures a second at most; 0 = the display's rate
  // the frame-rate counter in a corner of the window (ui/fps_counter.h; docs/SETTINGS.md "The frame-rate counter")
  bool fps_counter = false;
  int fps_counter_detail = kFpsDetails;  // the pictures a second only, or with the game's frames, ms, resolution, API
  int fps_counter_corner = kTopRight;    // the window's corner (not the picture's)
  // [audio]
  int volume = 100;           // %, the sound card's output only
  std::string audio_device;   // the sound card by name, "" = the system's default
  int audio_latency_ms = 50;  // the output buffer the game's sound is kept ahead by
  // [controls] (the controller ports themselves are in input.ini)
  // "Older gamepads (DirectInput)": SDL's DirectInput detection runs (generic PC gamepads in D-input mode, many arcade
  // sticks, wheels, GameCube-to-USB adapters in PC mode and PlayStation 3 gamepads need it; Xbox (XInput),
  // PlayStation 4 / 5 and Switch Pro (HIDAPI) gamepads never do). Off by default: on some PCs its detection takes 0.15 s to over 1 s after every device change,
  // and the controls stand still meanwhile (docs/INPUT_AND_SAVES.md "Older gamepads").
  bool older_gamepads = false;
  // [hotkeys] (SDL scancodes; 0 = none)
  int key_menu = SDL_SCANCODE_F1;          // opens the in-game menu
  int key_fullscreen = SDL_SCANCODE_F11;   // window <-> fullscreen
  int key_report = SDL_SCANCODE_F12;       // problem report (docs/DIAGNOSTICS.md)
  int key_fps_counter = SDL_SCANCODE_F10;  // the frame-rate counter on / off
  int menu_pad_combo = kComboBackStart;    // a gamepad's way to open the in-game menu
  // [diagnostics]
  // stall lines name the busiest other programs (off: the system's CPU use only); opt-in since 1.0.1
  bool name_other_programs = false;

  // Keys of the file this program does not know (written by a newer version): written back unchanged.
  struct Extra {
    std::string section, key, value;
  };
  std::vector<Extra> extra;
};

// One setting of the file: where it is, what it is, how it applies.
struct Field {
  const char* section;
  const char* key;
  enum Kind : uint8_t { kBool, kInt, kChoice, kText, kKey } kind;
  Apply apply;
  const char* help;                    // one line; written above the key in the file
  int min = 0, max = 0;                // kInt
  const char* const* names = nullptr;  // kChoice: the names in the file, in enum order
  int name_count = 0;
  bool Settings::* b = nullptr;         // kBool
  int Settings::* i = nullptr;          // kInt, kChoice, kKey
  std::string Settings::* s = nullptr;  // kText
};
const std::vector<Field>& fields();
const Field* find_field(const std::string& section, const std::string& key);

// <save_dir>/settings.ini ("" without a save folder).
std::string file_path(const std::string& save_dir);

// Clamps numbers to their ranges, unknown choices and keys to the defaults, window sizes to 320x240..16384x16384.
void validate(Settings& s);

// The file's text (comments, sections, every setting) and back. from_text starts from the defaults, reads the known
// keys (a value that cannot be read keeps the default and adds a line to `warnings`), keeps unknown keys in
// Settings::extra, migrates older versions and validates.
std::string to_text(const Settings& s);
Settings from_text(const std::string& text, std::vector<std::string>* warnings = nullptr);

// Reads the file (false if it does not exist or cannot be read: `s` = the defaults) / writes it crash-safely. save()
// writes every setting of `s` but [graphics] wide_screen_request, which keeps the value the file has (the program's
// own note, which the game thread may have changed since `s` was loaded: the launcher and the in-game menu write their
// copies); save_wide_screen_request() sets that one key and keeps the rest of the file.
bool load(const std::string& path, Settings& s, std::vector<std::string>* warnings = nullptr);
bool save(const std::string& path, const Settings& s);
bool save_wide_screen_request(const std::string& path, bool pending);

// The game state the Wide Screen request's watch reads after every presented frame (wide_screen_game.c, read only).
struct WideScreenGame {
  int data_mode = 0;              // the game data's screen mode (g_save_data.screen_mode: 0 Normal, 1 Wide Screen)
  uint32_t save_time = 0;         // the game data's save time (0 until game data was loaded from a card or made on it)
  int screen_mode = 0;            // the mode the game shows (g_prog_screen_mode: 0 Normal, 1 Wide Screen)
  bool screen_mode_page = false;  // the scene is OPTIONS > Screen Mode (MD_OPTION / SMD_OPTION_WIDE)
};

// The end of a pending Wide Screen request (docs/WIDESCREEN.md "The game's Wide Screen
// option"), fed after every presented frame. frame() says:
//   saved  - the game data has Wide Screen on in a frame whose save time changed. The game sets the save time only when
//            it loads game data from the card and when it makes a new game file with a name (the name entry; OPTIONS >
//            Memory Card > Manage Game Data > Save on a card without game data), not at its other saves (the Screen
//            Mode page's "Save changes?", the saves after races): so this is game data saved with Wide Screen by an
//            earlier start (or this one) and loaded now, or a new game file made with Wide Screen on: the request is
//            done;
//   normal - the player left OPTIONS > Screen Mode with Normal: the mode shown was set to Normal on the page (A on
//            Normal, or "Save changes?" NO after Wide Screen was set) and, when the page is left, both the game data's
//            mode and the mode shown are Normal ("Save changes?" YES, or no question because the game data was Normal
//            already). The game's own setting wins: the request is dropped;
//   loaded - the game data's screen mode went from Wide Screen back to Normal outside the Screen Mode page: game data
//            loaded from a memory card (OPTIONS > Memory Card > Manage Game Data > Load, the mode select's load from
//            the card in slot B), the same card again or another one, whatever its save time. No choice of the player:
//            the request stays and is asked again at the next start (reported only for the session log);
//   none   - anything else (also the start's load of game data in Normal: no choice either).
struct WideScreenWatch {
  enum Result { kNone, kSaved, kNormal, kLoaded };
  WideScreenGame last;      // the state at the last frame
  bool normal_set = false;  // on the Screen Mode page: the mode shown was set to Normal during this visit
  Result frame(const WideScreenGame& now);
};

// The settings that differ between `a` and `b` and only apply at the next start (for "takes effect after a restart").
std::vector<const Field*> restart_needed(const Settings& a, const Settings& b);

// [graphics] aspect_ratio: "game" -> -1, "auto" -> -2, "21:9" / "2.37" -> the aspect (1..8), anything else -> 0 (not
// understood; validate() puts back the default). target_aspect(): the aspect the ultrawide option widens races to
// (port/vi set_target_aspect): "auto" = the window's shape; 0 = no widening (the game's own, or not wider than 16:9).
// The widening needs the game's own Wide Screen option: choosing a target above 0 in the launcher or the in-game menu
// switches it on, and the game's own Normal (4:3) wins otherwise (docs/WIDESCREEN.md "The game's Wide Screen option").
float aspect_value(const std::string& text);
float target_aspect(const std::string& text, int window_width, int window_height);

// [graphics] hud_position as the ultrawide option's HUD spread (port/vi set_hud_spread): centered 0, edges 1.
float hud_spread_of(int hud_position);

// "Scaling into the window" (ScalingMode) of smooth_scaling and scaling_filter, and back.
int scaling_mode(const Settings& s);
void set_scaling_mode(Settings& s, int mode);

// The command-line switches of the other graphics options (0.4.0; docs/SETTINGS.md "Command line"), each with its input
// script command (docs/SETTINGS.md "Development commands of input scripts"): "--sharpening 60" sets the setting for
// this run (it wins over settings.ini, also in headless and scripted runs, and is not saved; the in-game menu keeps it
// out of settings.ini unless the player changes it there), "!sharpening=60" switches the renderer live during a
// scripted run (as the in-game menu does; settings.ini is not changed). The values are the setting's names in the
// file, numbers in its range, and for --scaling: smooth, area or sharp (ScalingMode).
struct RunOption {
  const char* option;   // the command line's switch, e.g. "--texture-filter"
  const char* command;  // the input scripts' command, e.g. "texture-filter" ("!texture-filter=nearest")
  const char* key;      // the setting in [graphics] ("" for --scaling: smooth_scaling and scaling_filter)
};
const std::vector<RunOption>& run_options();
// The option's value in `s` (a choice's index, a number, ScalingMode), and setting it.
int run_option_value(const RunOption& o, const Settings& s);
void set_run_option(const RunOption& o, Settings& s, int value);
// `text` as a value of the option (false: not one of its names / not a number in its range).
bool parse_run_option(const RunOption& o, const std::string& text, int& value);
// The value's name ("nearest", "60") and the option's values for messages ("off or on", "-50..50").
std::string run_option_name(const RunOption& o, int value);
std::string run_option_values(const RunOption& o);

// Key names for the file and the UI (SDL scancode names; "none" for 0).
std::string key_name(int scancode);
int key_from_name(const std::string& name);  // -1 if unknown

}  // namespace fzgx::app::settings
