// The in-game menu's gamepad combination (docs/SETTINGS.md "The in-game menu"; settings.ini [hotkeys] menu_gamepad):
// hold Back and press Start (or hold Start and press Back), or the Guide button.
//
// A button counts as held when the event pump saw it go down and not up yet, or when the input thread's snapshot has it
// (pad/host_gamepads.h host::button). Both are needed: Back and Start pressed within one SDL update (the input thread
// pushes both events during that update and publishes its snapshot after it) reach the event pump before the snapshot
// shows either, so the snapshot alone would miss the combination; a button held since before
// the pump looked (the launcher, the program's start) shows only in the snapshot. Every event of every event pump that
// can open or close the in-game menu goes through event(), so a button's release is never missed (a held state left
// behind would open the menu at the next Start alone); the game's pump and the menu's own loop (ui/game_menu.cpp).
// Main thread only. Header-only: tests/app/test_menu_combo.cpp checks it with made-up events.
#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <map>

#include "settings.h"

namespace fzgx::app::ui {

class MenuCombo {
 public:
  using Snapshot = bool (*)(uint32_t which, int button);  // the input thread's snapshot (host::button)

  // Every event of the event pump. True when this one completes the combination `combo` (settings::MenuPadCombo).
  bool event(const SDL_Event& e, int combo, Snapshot snapshot) {
    switch (e.type) {
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        const SDL_JoystickID which = e.gbutton.which;
        const int b = e.gbutton.button;
        if (b >= 0 && b < 32) held_[which] |= 1u << b;
        if (combo == settings::kComboGuide) return b == SDL_GAMEPAD_BUTTON_GUIDE;
        if (combo != settings::kComboBackStart) return false;
        if (b == SDL_GAMEPAD_BUTTON_START) return held(which, SDL_GAMEPAD_BUTTON_BACK, snapshot);
        if (b == SDL_GAMEPAD_BUTTON_BACK) return held(which, SDL_GAMEPAD_BUTTON_START, snapshot);
        return false;
      }
      case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        const auto it = held_.find(e.gbutton.which);
        if (it != held_.end() && e.gbutton.button < 32) {
          it->second &= ~(1u << e.gbutton.button);
          if (!it->second) held_.erase(it);
        }
        return false;
      }
      case SDL_EVENT_GAMEPAD_REMOVED:
        held_.erase(e.gdevice.which);
        return false;
      default:
        return false;
    }
  }

 private:
  bool held(SDL_JoystickID which, int button, Snapshot snapshot) const {
    const auto it = held_.find(which);
    if (it != held_.end() && ((it->second >> button) & 1u)) return true;
    return snapshot && snapshot(static_cast<uint32_t>(which), button);
  }

  std::map<SDL_JoystickID, uint32_t> held_;  // the buttons the events said are down, per gamepad
};

// The in-game menu's own loop: whether the gamepad event `e` closes the menu (back to the game): Start, or the
// combination (`combo`: MenuCombo::event's answer for it) - not while the question before Quit / Restart now is open
// (`asking`), and not while the mouse pointer rests on the Controls page's controller picture (`on_test_view`: there a
// gamepad's buttons only light the picture up, Start too; Escape and F1 still close the menu).
inline bool gamepad_closes_menu(const SDL_Event& e, bool combo, bool asking, bool on_test_view) {
  return e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && !asking && !on_test_view &&
         (e.gbutton.button == SDL_GAMEPAD_BUTTON_START || combo);
}

}  // namespace fzgx::app::ui
