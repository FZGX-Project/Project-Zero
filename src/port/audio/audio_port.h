// Platform-layer audio: the native AX mixer, host output, and the hooks other port modules use.
// See docs/AUDIO.md. Not used by game code (the game sees include/dolphin/ax.h & co.).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fzgx::port::audio {

constexpr int kAxRate = 32000;   // AX mixing rate (console)
constexpr int kAxFrame = 160;    // samples per 5 ms AX frame
constexpr int kOutRate = 48000;  // host output rate
constexpr int kOutFrame = 240;   // output samples per AX frame (3:2)

// Opens the host audio device unless `headless` (then frames are paced by console time and
// discarded, or captured). Registers service() with the scheduler. Safe to call more than once.
void init(bool headless);

// Development (fzgx --null-audio): init() opens a silent device instead of the sound card, also when headless: it
// plays at kOutRate by console time (taking from the ring at every service what it played since, `period_frames`
// asked for ahead like a sound card's buffer), so the device output path (ring, device pacing, latency) runs without
// sound on the speakers - in real time, and deterministically in virtual time. Call before init().
void use_null_device(int period_frames = 480);

// Player settings of the sound card output (docs/SETTINGS.md). The sound card by its name ("" = the system's default
// device) and the output latency (what the ring buffer is kept filled to, in ms, 20..250; default 50): set before
// init(), or later while the game runs (on the game context, e.g. in the in-game menu): a new sound card moves the
// output stream to it at once, a new latency applies from the next service. The volume (0..1, default 1) applies at
// once; it scales only what the sound card plays (the captured output of set_capture -- --audio-out, problem reports --
// keeps the game's level).
void set_output_device(const std::string& name);
void set_output_latency_ms(int ms);
void set_volume(float volume);
float volume();
// The in-game menu (docs/SETTINGS.md): the sound card stops taking sound (what was prepared stays and plays on at the
// resume); the null device and headless runs pause with the console clock (port.h set_clock_paused). Game context.
void set_paused(bool paused);
// The names of the sound cards for output (needs SDL's audio subsystem; empty without).
std::vector<std::string> output_devices();

// The sound card chosen by its name follows the devices that come and go while the game runs (docs/AUDIO.md "The
// sound card"): when it is unplugged the system's default device plays, when a device with its name is connected
// again (or for the first time, if it was missing at the start) the sound moves to it by itself. Every move is a line
// in the session log. Called at the end of each event pump of the game thread (the game's, the in-game menu's, the
// paused game's while its window is not in front): game context, it may reopen the stream. A chosen device that is
// connected but does not open leaves the default device playing and is tried again 2 s later (three times), then at
// the next device event. Does nothing without a sound card stream (headless, --null-audio), for the system's default
// device (SDL follows Windows' default itself), and when no playback device came or went since the last call (SDL's
// device events set a flag) and no try is due.
void check_output_device();

// Where the sound card's stream plays (game context; no SDL call: the Audio page asks every frame).
enum class OutputRoute {
  none,                 // no sound card stream (headless, --null-audio, before init, or it could not be opened)
  system_default,       // no device chosen by name: the system's default device (SDL follows it)
  chosen,               // the device chosen by name
  default_instead,      // a device is chosen by name but not connected: the default device plays until it is
  default_open_failed,  // the chosen device is connected but could not be opened: the default device plays
  silent,               // the chosen device is gone and no other device could be opened: no sound
};
OutputRoute output_route();
// The route in words for the log and the problem reports ("the system's default device", "the default device: the
// chosen \"X\" is not connected", ...).
std::string output_route_text();

// Whether a device (the sound card or the null device) plays the output in real time: then the AX frames run ahead
// of what is heard by the output latency (the ring, ~50 ms, plus the device's buffer).
bool output_device_active();

// The output frame (kOutRate, counted like frames_run() * kOutFrame) at the speaker now: estimated from what the
// device took and the host time since (for the sound card without the system mixer's own latency, which SDL does not
// report). Without a device: the end of the last AX frame. Never goes backwards.
double heard_out_frame();
void shutdown();

// Runs the AX frames that are due: called at safe points (registered with add_service).
void service();

// Runs exactly `frames` AX frames now (tests, tools). Output goes to the capture sink and the device.
void run_frames(int frames);

// Receives every output block (interleaved stereo s16 at kOutRate). Pass {} to remove.
void set_capture(std::function<void(const int16_t* stereo, size_t frames)> sink);

// Something that adds samples to the main bus every AX frame (CRI stream players).
// `l`/`r` are kAxFrame samples at kAxRate in 16-bit sample scale.
using FrameMixer = void (*)(int32_t* l, int32_t* r, int n);
void add_frame_mixer(FrameMixer fn);

// Total AX frames run since init (diagnostics).
uint64_t frames_run();
// Diagnostics (session log, docs/DIAGNOSTICS.md): the output device and how it has played so far.
struct OutputInfo {
  bool sound_card = false;       // the host's sound card plays the output
  bool null_device = false;      // --null-audio
  const char* device = "";       // the sound card's name (SDL), "" without one
  int device_rate = 0;           // the device's own format (SDL converts kOutRate to it)
  int device_channels = 0;
  int device_buffer_frames = 0;  // the device's buffer at device_rate
  double latency_ms = 0;         // ring target fill plus the device buffer (the system mixer adds its own)
  uint64_t underruns = 0;        // device requests the ring could not fill completely (heard as gaps)
  uint64_t dropped = 0;          // AX frames that did not fit into the ring (never played)
  // where the stream plays (output_route), and the times it moved to another device (a choice, a device lost or back)
  OutputRoute route = OutputRoute::none;
  uint64_t switches = 0;
};
OutputInfo output_info();
// Development (fzgx --mem-log): voices and sound memory in use, to see that none of them grows over a long session.
struct Usage {
  int voices_acquired = 0;   // AX voices not on the free list
  int voices_running = 0;    // ... of them playing
  uint32_t aram_bytes = 0;   // ARAM allocated (the ARAlloc stack)
  uint32_t aram_blocks = 0;  // ARAlloc blocks not freed
};
Usage usage();

// Development trace on stderr, on when the environment has FZGX_AUDIO_TRACE=1: stream starts/stops and voice
// starts, stamped with the audio time (AX frames run x 5 ms; the position in an --audio-out file).
bool trace_on();
void trace(const char* fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

// ---- internal (shared by the audio sources) ---------------------------------------------------

namespace detail {
void ensure_service();              // registers service() once
void ax_frame(int16_t* out_lr32k);  // runs one AX frame -> kAxFrame stereo samples at 32 kHz
bool ax_initialized();
uint8_t* aram();                                 // 16 MB
void aram_usage(uint32_t& bytes, uint32_t& blocks);  // ARAlloc stack (usage())
uint16_t compressor_gain(int ramp, int sample);  // the DSP compressor's gain table (tests)

// check_output_device's choice (pure; tests). The device the stream should be open on, given the chosen name ("" =
// the system's default), the device it is open on (a playback device's id, or kDefaultOutputDevice), the playback
// devices connected now and a device not to try again yet (its opening just failed; 0 = none). The device it is open
// on stays while it is connected under the chosen name (no switching between two devices of one name); else the last
// connected device with the chosen name (the start chooses the same); else the default device.
constexpr uint32_t kDefaultOutputDevice = 0xFFFFFFFFu;  // SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK
struct OutputDevice {
  uint32_t id = 0;
  std::string name;
};
uint32_t choose_output_device(const std::string& chosen, uint32_t open_on, const std::vector<OutputDevice>& connected,
                              uint32_t not_now);
// Tests: the playback devices the start and check_output_device see, instead of SDL's list (a device "unplugged" or
// "plugged in" without hardware; the input scripts' "!audio-device=gone|back"); {} = SDL's list again. Each call
// counts as a device event (the next check_output_device looks).
void set_output_devices_for_test(std::function<std::vector<OutputDevice>()> list);
int64_t device_frames_requested();  // tests: the frames the sound card's device asked for so far
}  // namespace detail

}  // namespace fzgx::port::audio
