// The setting "When the game window is not in front" (src/app/settings.h, docs/SETTINGS.md): [game] when_not_in_front
// keep_running (the default: the game goes on as it always did) or pause, a choice that applies at once; its round trip
// through the file's text, its names in any case, a value that cannot be read (the default stays, one warning), a file
// without the key (written by an older version: the default), and its place in [game]. Written against the generic
// field table (find_field), so that it builds without the setting and fails at run time. Then which runs the setting
// Pause applies to (not_in_front_pause_off): only a player's window that is shown; the reason of the others in the
// order they are checked (a hidden window that is not scripted never pauses: it never has the focus).
#include <cstdio>
#include <string>
#include <vector>

#include "settings.h"

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

namespace st = fzgx::app::settings;

int main() {
  const st::Field* f = st::find_field("game", "when_not_in_front");
  CHECK(f != nullptr);
  if (!f) {
    std::fprintf(stderr, "settings: no [game] when_not_in_front\n");
    return 1;
  }
  CHECK(f->kind == st::Field::kChoice && f->apply == st::Apply::Live && f->name_count == 2);
  CHECK(f->name_count == 2 && std::string(f->names[0]) == "keep_running" && std::string(f->names[1]) == "pause");
  const int keep = 0, pause = 1;  // (the names' order: keep_running, pause)

  // the default: keep running, written as such in [game] (before [graphics])
  const st::Settings d;
  CHECK(d.*f->i == keep);
  const std::string td = st::to_text(d);
  const size_t at = td.find("\nwhen_not_in_front = keep_running\n");
  CHECK(at != std::string::npos);
  CHECK(td.find("\n[game]\n") < at && at < td.find("\n[graphics]\n"));

  // pause: round trip, the text, any case
  st::Settings p = d;
  p.*f->i = pause;
  std::vector<std::string> w;
  const st::Settings r = st::from_text(st::to_text(p), &w);
  CHECK(w.empty() && r.*f->i == pause && st::to_text(r) == st::to_text(p));
  CHECK(st::to_text(p).find("\nwhen_not_in_front = pause\n") != std::string::npos);
  CHECK(st::from_text("[game]\nwhen_not_in_front = Pause\n").*f->i == pause);
  CHECK(st::from_text("[game]\nwhen_not_in_front = KEEP_RUNNING\n").*f->i == keep);
  // keep running again: back to the default text
  st::Settings k = r;
  k.*f->i = keep;
  CHECK(st::to_text(k) == td);

  // a value that cannot be read keeps the default (one warning); an older file without the key: the default
  w.clear();
  CHECK(st::from_text("[game]\nwhen_not_in_front = sleep\n", &w).*f->i == keep && w.size() == 1);
  w.clear();
  CHECK(st::from_text("[general]\nversion = 2\n[game]\ndisc = x.iso\n", &w).*f->i == keep && w.empty());
  // validate() puts an out-of-range choice back to the default
  st::Settings bad = d;
  bad.*f->i = 7;
  st::validate(bad);
  CHECK(bad.*f->i == keep);
  // it applies at once: no "takes effect after a restart"
  CHECK(st::restart_needed(d, p).empty());

  // which runs Pause applies to: (window, scripted, unattended)
  auto off = [](bool window, bool scripted, bool unattended) {
    const char* why = st::not_in_front_pause_off(window, scripted, unattended);
    return std::string(why ? why : "");
  };
  CHECK(off(true, false, false).empty());                   // a player's window that is shown
  CHECK(off(true, false, true) == "a window nobody sees");  // never has the focus: it would pause for ever
  CHECK(off(true, true, false) == "a scripted run");
  CHECK(off(true, true, true) == "a scripted run");  // (the reason of the first condition that applies)
  CHECK(off(false, false, true) == "headless (no window)");
  CHECK(off(false, true, true) == "headless (no window)");

  if (failures)
    std::fprintf(stderr, "%d check(s) failed\n", failures);
  else
    std::printf("settings (when the game window is not in front): all checks passed\n");
  return failures ? 1 : 0;
}
