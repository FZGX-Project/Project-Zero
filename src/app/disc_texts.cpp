// The long texts the application hands to the game at start (disc_texts.h).
#include "disc_texts.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <vector>

#include "text_windows.h"

namespace fzgx::app::disc_texts {

bool load(const std::string& data_dir, std::string& why) {
  std::vector<uint8_t> windows[kTextWindowCount];
  bool ok = true;
  for (int i = 0; i < kTextWindowCount && ok; i++) {
    const TextWindow& w = kTextWindows[i];
    if (disc_texts_game_size(i) != w.size) {
      why = std::string("the program's buffer for ") + w.name + " has another size";
      ok = false;
    } else {
      ok = read_text_window(data_dir, w, windows[i], why);
    }
  }
  if (!ok) {
    std::printf("data: the long texts could not be read (%s)\n", why.c_str());
    return false;
  }
  for (int i = 0; i < kTextWindowCount; i++) disc_texts_game_copy(i, windows[i].data(), windows[i].size());
  std::printf("data: the long texts read from files/fze.profile.rel, fze.story.rel, fze.interview.rel\n");
  return true;
}

std::string failure_message(const std::string& why) {
  return "The game's texts could not be read from the data folder:\n" + why +
         "\nStart the program again: a damaged data folder is extracted from your disc once more.";
}

bool load_or_tell(const std::string& data_dir, bool unattended) {
  std::string why;
  if (load(data_dir, why)) return true;
  const std::string message = failure_message(why);
  std::fprintf(stderr, "%s\n", message.c_str());
  if (!unattended) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Project Zero", message.c_str(), nullptr);
  return false;
}

}  // namespace fzgx::app::disc_texts
