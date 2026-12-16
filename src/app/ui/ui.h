// The UI of the application (docs/SETTINGS.md): one Dear ImGui context for the launcher and the in-game menu, drawn
// in the game's window by the renderer's overlay (render.h "UI overlay"), so the UI is the same with every graphics
// backend and on every platform. In a window it takes the SDL events (imgui_impl_sdl3); headless (the development
// dumps of UI pages) it gets its input from the caller (synthetic mouse and keys).
//
// Threading: the main thread (the one that runs the window's event pump and presents).
#pragma once

#include <SDL3/SDL.h>

#include <string>

struct ImVec2;
struct ImDrawData;

namespace fzgx::app::ui {

// Starts the UI (after render::init). `window` = nullptr: headless, the display size is set_headless_size's.
bool init(SDL_Window* window);
void shutdown();
bool initialized();

// Gives an SDL event to the UI. True if the UI uses it (the game should then not see a key or mouse press).
bool process_event(const SDL_Event& e);

// One UI frame: begin_frame() starts it (sizes, scale, the platform and renderer backends' new frame, ImGui's), the
// caller draws ImGui windows, end_frame() finishes it and hands the draw data to the renderer: the next
// render::present() draws it over the picture. take_input = false: the frame reads no gamepad and the mouse counts as
// outside the window, so nothing it draws is hovered or pressed (the in-game menu's wait for graphics; SDL's events
// reach the UI only through process_event, which the caller then does not call either).
void begin_frame(bool take_input = true);
void end_frame();

// A frame of the frame-rate counter while the game runs (fps_counter.h): ImGui's frame without the platform backend (no
// events, mouse or gamepads are read: it takes no input), its display size from `window`. False (no frame begun) when
// the window has no size (minimised). end_overlay_frame() renders it and returns the draw data (valid until the next
// UI frame); the caller hands it to the renderer (render::set_overlay) before each present.
bool begin_overlay_frame(SDL_Window* window);
ImDrawData* end_overlay_frame();

// Forgets keys, buttons and the mouse the UI thinks are held (the in-game menu opens after events it did not see)
// and ends text input (the game wants none).
void reset_input();

// The UI's scale: from the window's size (a 720-pixel-high window = 1) and the display's scale, at least 1.
float scale();

// The last widget's tooltip (shown while the mouse rests on it, as ImGui::SetItemTooltip; plain text, no format),
// wrapped at tooltip_width(): every tooltip of the launcher and the in-game menu goes through it, so none runs off the
// window's edge.
void item_tooltip(const char* text);
// The width tooltips wrap at: about 60 % of the window, at most 600 pixels at scale 1.
float tooltip_width();

// Headless: the display size of the dumps and the synthetic input of the next frame.
void set_headless_size(int width, int height);
void headless_mouse(float x, float y, bool down);
void headless_key(SDL_Scancode key, bool down);  // a key for ImGui (navigation, text fields)
void headless_text(const std::string& utf8);

// Development (the dumps' scripts): the rectangle of a widget drawn this frame, by the name the UI code gave it with
// tag(); false if no widget of that name was drawn.
void tag(const char* name);  // names the last widget drawn (ImGui's "last item")
void tag_rect(const char* name, float x0, float y0, float x1, float y1);  // names a rectangle of the frame
bool tagged_rect(const std::string& name, float& x0, float& y0, float& x1, float& y1);

}  // namespace fzgx::app::ui
