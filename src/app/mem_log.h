// Development (ProjectZero --mem-log FILE [--mem-every N]): a CSV line every N presented frames and at every change of
// the game's scene (mode, submode, race state), with what a long session could leak or let grow: process memory,
// handles and threads, the renderer's resources (render.h resources()), voices, ARAM and stream players (audio_port.h /
// cri_port.h usage()), the game's heaps (dev_memory.h) and the scheduler. tools/perf/longplay_report.py summarises it
// and judges it by its long-play rules.
#pragma once

#include <string>

namespace fzgx::app {

bool mem_log_open(const std::string& path, long every);
// Called after each present (game thread, between two frames).
void mem_log_frame(long frame);
void mem_log_close();

}  // namespace fzgx::app
