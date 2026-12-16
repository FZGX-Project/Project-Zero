/* The long texts of three menu modules the application hands to the game at start: the pilots' biographies with each
 * machine's engine and maker, the story chapters' titles, synopses and mission texts, and the interview's reporter
 * lines with the news headlines. They are disc data, never part of the program: they are read from the user's
 * extracted <data>/files/fze.profile.rel, fze.story.rel and fze.interview.rel (one window of each module's .data,
 * tools/extract/text_windows.h, each checked by its SHA-1) and copied into the game's buffers (src/game/dol/
 * disc_texts.h), which are never written again. A data folder that lacks them is not ready (data_folder_is_valid), so
 * the program extracts the disc again before the game starts; if the files still cannot be read here, the program
 * stops with a message: the game never runs with empty texts. */
#ifndef FZGX_APP_DISC_TEXTS_H
#define FZGX_APP_DISC_TEXTS_H

#ifdef __cplusplus
extern "C" {
#endif

/* disc_texts_game.c: the size of the game's buffer for window `which` (text_windows.h: 0 the biographies, 1 the story,
 * 2 the interview), 0 for another number. */
unsigned long disc_texts_game_size(int which);
/* Copies `size` bytes into the game's buffer for window `which`; `size` must be disc_texts_game_size(which). */
void disc_texts_game_copy(int which, const void* bytes, unsigned long size);

#ifdef __cplusplus
}

#include <string>

namespace fzgx::app::disc_texts {

// Reads the three windows from <data_dir> and copies them into the game's buffers. All or nothing: false (and `why`
// says why) when a file is missing, a window cannot be found or has other bytes, or the game's buffer has another size;
// then nothing is copied. Writes one session-log line either way: "data: the long texts read from
// files/fze.profile.rel, fze.story.rel, fze.interview.rel", or "data: the long texts could not be read (<why>)".
// Call before game_main.
bool load(const std::string& data_dir, std::string& why);
// The message's text when load failed (`why` as load gave it): the program stops and is started again, which
// extracts a damaged data folder from the disc once more.
std::string failure_message(const std::string& why);
// load, and when it fails the message on standard error and, unless `unattended`, in a message box. The caller stops
// the program on false.
bool load_or_tell(const std::string& data_dir, bool unattended);

}  // namespace fzgx::app::disc_texts

#endif

#endif
