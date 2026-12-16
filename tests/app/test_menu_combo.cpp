// The in-game menu's gamepad combination (src/app/ui/menu_combo.h) with made-up SDL events and a made-up snapshot of
// the input thread:
// - Back and Start pressed within one SDL update: both events come before the snapshot shows
//   either - the combination is seen, in either order;
// - a button held since before the event pump looked (only the snapshot has it) still counts;
// - a released button no longer counts (else Start alone would open the menu), also after the gamepad was removed;
// - each gamepad has its own buttons; Guide and none;
// - in the menu's own loop Start or the combination closes the menu, but not while its question is open or the mouse
//   pointer rests on the Controls page's controller picture (there Start only lights the picture up).
#include <SDL3/SDL.h>

#include <cstdio>

#include "settings.h"
#include "ui/menu_combo.h"

namespace st = fzgx::app::settings;
using fzgx::app::ui::MenuCombo;

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

// the snapshot: gamepad 7's held buttons (bit per SDL_GamepadButton)
static uint32_t g_snapshot = 0;
static bool snapshot(uint32_t which, int button) { return which == 7 && ((g_snapshot >> button) & 1u); }

static SDL_Event button(SDL_JoystickID which, int b, bool down) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
  e.gbutton.which = which;
  e.gbutton.button = static_cast<Uint8>(b);
  e.gbutton.down = down;
  return e;
}

static SDL_Event removed(SDL_JoystickID which) {
  SDL_Event e{};
  e.type = SDL_EVENT_GAMEPAD_REMOVED;
  e.gdevice.which = which;
  return e;
}

int main() {
  const int back_start = st::kComboBackStart;
  {  // within one update: the events alone (the snapshot has neither yet), Back first
    MenuCombo c;
    g_snapshot = 0;
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_BACK, true), back_start, snapshot));
    CHECK(c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), back_start, snapshot));
  }
  {  // ... Start first
    MenuCombo c;
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), back_start, snapshot));
    CHECK(c.event(button(7, SDL_GAMEPAD_BUTTON_BACK, true), back_start, snapshot));
  }
  {  // Back held since before (only the snapshot knows), then Start
    MenuCombo c;
    g_snapshot = 1u << SDL_GAMEPAD_BUTTON_BACK;
    CHECK(c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), back_start, snapshot));
    g_snapshot = 0;
  }
  {  // released: Start alone afterwards is no combination
    MenuCombo c;
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_BACK, true), back_start, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_BACK, false), back_start, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), back_start, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_START, false), back_start, snapshot));
    // removed while Back was held: forgotten
    CHECK(!c.event(button(9, SDL_GAMEPAD_BUTTON_BACK, true), back_start, snapshot));
    CHECK(!c.event(removed(9), back_start, snapshot));
    CHECK(!c.event(button(9, SDL_GAMEPAD_BUTTON_START, true), back_start, snapshot));
  }
  {  // another gamepad's Back does not count
    MenuCombo c;
    CHECK(!c.event(button(8, SDL_GAMEPAD_BUTTON_BACK, true), back_start, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), back_start, snapshot));
  }
  {  // Guide; none
    MenuCombo c;
    CHECK(c.event(button(7, SDL_GAMEPAD_BUTTON_GUIDE, true), st::kComboGuide, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_BACK, true), st::kComboGuide, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), st::kComboGuide, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_GUIDE, true), st::kComboNone, snapshot));
    CHECK(!c.event(button(7, SDL_GAMEPAD_BUTTON_START, true), st::kComboNone, snapshot));
  }
  {  // closing the menu with a gamepad (gamepad_closes_menu)
    using fzgx::app::ui::gamepad_closes_menu;
    const SDL_Event start = button(7, SDL_GAMEPAD_BUTTON_START, true), a = button(7, SDL_GAMEPAD_BUTTON_SOUTH, true);
    const SDL_Event start_up = button(7, SDL_GAMEPAD_BUTTON_START, false);
    CHECK(gamepad_closes_menu(start, false, false, false));
    CHECK(gamepad_closes_menu(a, true, false, false));  // the combination's second button
    CHECK(!gamepad_closes_menu(a, false, false, false));
    CHECK(!gamepad_closes_menu(start_up, false, false, false));
    CHECK(!gamepad_closes_menu(start, false, true, false));  // the question is open
    CHECK(!gamepad_closes_menu(start, false, false, true));   // the pointer on the controller picture: a button test
    CHECK(!gamepad_closes_menu(a, true, false, true));
  }
  if (failures) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all menu combination tests passed\n");
  return 0;
}
