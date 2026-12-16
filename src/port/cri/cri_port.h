// Host-side hooks of the CRI middleware port (set by the application).
#pragma once

#include <string>

namespace fzgx::port::cri {

// Development (fzgx --movie-sync FILE): writes a CSV line per presented frame of a playing Sofdec movie - the movie
// frame on the screen against the movie audio at the speaker (heard_out_frame: with the sound card or the null device,
// the output latency is taken into account) - and a summary line per movie (offset mean/min/max, share of presents
// showing the right frame, drift, start and end). See docs/AUDIO.md "Checking movie A/V sync".
void set_movie_sync_log(const std::string& path);

// Development (fzgx --mem-log): stream players in use, to see that none of them is left over in a long session.
struct Usage {
  int adx_players = 0;   // ADXT handles created and not destroyed (at most 16)
  int adx_open = 0;      // ... of them with an open stream file
  int adx_playing = 0;   // ... of them not stopped
  size_t adx_buffered = 0;  // bytes of compressed data and decoded samples held by them
  int movie_players = 0;  // Sofdec players
};
Usage usage();

// Development (input script "!bgm"): the disc path of the file the stream player `player` (an ADXT handle) was last
// started with, "" when it is stopped or not a player.
std::string stream_file(const void* player);

}  // namespace fzgx::port::cri
