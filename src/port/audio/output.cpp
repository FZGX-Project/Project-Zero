// Host audio output: pulls AX frames at safe points, resamples 32 kHz -> 48 kHz (exact 2:3) and
// queues the result in a ring buffer that the SDL3 device callback drains.
//
// Pacing: with a device, frames are produced while the ring holds less than ~50 ms (the device
// clock drives the sound driver like the console's audio clock did); headless or in virtual time,
// one frame is produced per 5 ms of console time.
//
// Devices: the host's sound card (SDL3), or for development the null device (use_null_device, fzgx --null-audio): a
// sound card that plays nothing, clocked by console time (now()): at every service it takes from the ring what it
// has played since, keeping one period asked for ahead, so the device path (ring, device pacing, output latency) runs
// without sound on the speakers - in real time, and deterministically in virtual time. heard_out_frame() estimates
// from what the device took the output frame at the speaker (the movie player's clock).
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "audio_port.h"
#include "dolphin/os.h"
#include "port.h"
#include "stall_marker.h"

namespace fzgx::port::audio {
namespace {

// ---- single-producer / single-consumer ring of stereo s16 frames --------------------------------

class Ring {
 public:
  explicit Ring(size_t frames) : buf_(frames * 2), cap_(frames) {}
  size_t fill() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_acquire); }
  size_t write(const int16_t* src, size_t frames) {
    const size_t w = w_.load(std::memory_order_relaxed);
    const size_t free = cap_ - (w - r_.load(std::memory_order_acquire));
    if (frames > free) frames = free;
    for (size_t i = 0; i < frames; i++) {
      const size_t at = ((w + i) % cap_) * 2;
      buf_[at] = src[2 * i];
      buf_[at + 1] = src[2 * i + 1];
    }
    w_.store(w + frames, std::memory_order_release);
    return frames;
  }
  size_t read(int16_t* dst, size_t frames) {
    const size_t r = r_.load(std::memory_order_relaxed);
    const size_t avail = w_.load(std::memory_order_acquire) - r;
    if (frames > avail) frames = avail;
    for (size_t i = 0; i < frames; i++) {
      const size_t at = ((r + i) % cap_) * 2;
      dst[2 * i] = buf_[at];
      dst[2 * i + 1] = buf_[at + 1];
    }
    r_.store(r + frames, std::memory_order_release);
    return frames;
  }
  void clear() { r_.store(w_.load()); }

 private:
  std::vector<int16_t> buf_;
  size_t cap_;
  std::atomic<size_t> w_{0}, r_{0};
};

// ---- 32 kHz -> 48 kHz: 16-tap windowed-sinc interpolation at the three phases 0, 2/3, 1/3 ----------

constexpr int kTaps = 16;
constexpr int kHist = 16;
float g_kernel[3][kTaps];
float g_hist[2][kHist];

double bessel_i0(double x) {
  double sum = 1, term = 1;
  for (int k = 1; k < 30; k++) {
    term *= (x / (2 * k)) * (x / (2 * k));
    sum += term;
  }
  return sum;
}

void init_kernel() {
  const double cutoff = 0.90, beta = 8.0;  // pass band to ~14.4 kHz, stop band at 16 kHz
  for (int p = 0; p < 3; p++) {
    const double frac = p / 3.0;  // phase 0: 0, phase 1: 1/3, phase 2: 2/3
    double sum = 0, w[kTaps];
    for (int k = 0; k < kTaps; k++) {
      const double x = (k - (kTaps / 2 - 1)) - frac;  // taps at -7 .. +8
      const double t = 3.141592653589793 * cutoff * x;
      const double sinc = std::fabs(x) < 1e-9 ? 1.0 : std::sin(t) / t;
      const double r = x / (kTaps / 2.0);
      const double win = std::fabs(r) >= 1.0 ? 0.0 : bessel_i0(beta * std::sqrt(1 - r * r)) / bessel_i0(beta);
      w[k] = sinc * win;
      sum += w[k];
    }
    for (int k = 0; k < kTaps; k++) g_kernel[p][k] = static_cast<float>(w[k] / sum);
  }
}

// 160 stereo samples at 32 kHz in, 240 out (8 input samples of latency).
void resample(const int16_t* in, int16_t* out) {
  float x[2][kHist + kAxFrame];
  for (int c = 0; c < 2; c++) {
    std::memcpy(x[c], g_hist[c], sizeof g_hist[c]);
    for (int i = 0; i < kAxFrame; i++) x[c][kHist + i] = in[2 * i + c];
    std::memcpy(g_hist[c], x[c] + kAxFrame, sizeof g_hist[c]);
  }
  for (int m = 0; m < kOutFrame; m++) {
    const int num = 2 * m;  // output m sits at input position 2m/3 (minus the latency)
    const int ip = num / 3 - 8, phase = num % 3;
    const float* k = g_kernel[phase];
    for (int c = 0; c < 2; c++) {
      const float* s = x[c] + kHist + ip - (kTaps / 2 - 1);
      float acc = 0;
      for (int t = 0; t < kTaps; t++) acc += s[t] * k[t];
      const long v = std::lrintf(acc);
      out[2 * m + c] = static_cast<int16_t>(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
    }
  }
}

// ---- state -----------------------------------------------------------------------------------------

bool g_service_registered = false;
bool g_initialized = false;
SDL_AudioStream* g_stream = nullptr;
Ring g_ring(kOutRate / 2);  // 0.5 s
std::function<void(const int16_t*, size_t)> g_capture;
uint64_t g_frames = 0;
OSTime g_start_ticks = -1;
uint64_t g_underruns = 0, g_dropped = 0;
bool g_in_service = false;

constexpr OSTime kTicksPerFrame = OS_TIMER_CLOCK / 200;  // 5 ms
size_t g_target_fill = kOutRate / 20;                    // 50 ms by default (set_output_latency_ms)
std::string g_device_name;                               // set_output_device: "" = the system's default
float g_volume = 1.0f;                                   // set_volume
bool g_paused = false;                                   // set_paused: the sound card's stream does not play
bool open_stream();                                      // the sound card's stream (below init)
bool SDLCALL device_watch(void*, SDL_Event* e);          // SDL's event watch (below init)

// ---- the device the stream plays on (check_output_device) --------------------------------------
static_assert(detail::kDefaultOutputDevice == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
SDL_AudioDeviceID g_open_on = 0;  // what g_stream was opened on: a playback device, or the default
OutputRoute g_route = OutputRoute::none;
uint64_t g_switches = 0;                     // moves of the stream to another device
std::atomic<bool> g_devices_changed{false};  // a playback device came or went (SDL's event, the event watch)
bool g_watching = false;                     // the event watch is installed
SDL_AudioDeviceID g_failed = 0;              // the chosen device whose opening failed (not tried again yet)
int g_failed_tries = 0;                      // ... how often in a row
int64_t g_retry_ns = -1;                     // host time of the next try (-1: at the next device event only)
constexpr int64_t kRetryNs = 2'000'000'000;  // a device just plugged in may need a moment before it opens
constexpr int kRetries = 3;
std::function<std::vector<detail::OutputDevice>()> g_devices_for_test;

// ---- what the device played (heard_out_frame) ---------------------------------------------------------
// Device frames are the frames a device asked for (stream frames from the ring, or silence when it ran dry); the
// device plays them at kOutRate. The frame at the speaker is the device frames played minus the silence the device
// inserted. The sound card notes at each take how many frames it asked for, how many came from the ring and its
// estimate of how many it has played, and the host time goes on from there; the null device knows what it played
// from the console clock.
std::atomic<int64_t> g_dev_requested{0};  // device frames asked for (stream + silence)
std::atomic<int64_t> g_dev_taken{0};      // stream frames taken from the ring
std::atomic<int64_t> g_dev_played{0};     // sound card: device frames played at the last take (estimate)
std::atomic<int64_t> g_dev_take_ns{-1};   // sound card: host time of the last take
std::atomic<int64_t> g_ring_lost{0};      // output frames that did not fit into the ring (never played)
std::atomic<int64_t> g_sdl_buffer{0};     // the SDL device's buffer (frames at kOutRate)
bool g_null_device = false;               // use_null_device() was called
bool g_null_active = false;               // the null device plays
int g_null_period = 480;
OSTime g_null_start = 0;  // console time at which the null device started playing

int64_t host_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// Takes `n` device frames from the ring into `dst` (silence for what the ring lacks).
void take(int16_t* dst, int n) {
  const size_t got = g_ring.read(dst, n);
  if (got < static_cast<size_t>(n)) {
    std::memset(dst + got * 2, 0, (n - got) * 4);
    if (g_frames > 0) g_underruns++;
  }
  g_dev_requested += n;
  g_dev_taken += static_cast<int64_t>(got);
}

void note_take(int64_t played) {
  g_dev_played.store(played, std::memory_order_relaxed);
  g_dev_take_ns.store(host_ns(), std::memory_order_release);
}

void SDLCALL device_callback(void*, SDL_AudioStream* stream, int additional, int) {
  int16_t tmp[512 * 2];
  int frames = additional / 4;
  while (frames > 0) {
    const int n = frames > 512 ? 512 : frames;
    take(tmp, n);
    SDL_PutAudioStreamData(stream, tmp, n * 4);
    frames -= n;
  }
  // what was asked for now plays after the device buffer that is playing (an estimate: the system mixer's own
  // latency is not known to SDL)
  const int64_t queued = SDL_GetAudioStreamQueued(stream) / 4;
  note_take(g_dev_requested.load() - std::max<int64_t>(queued, additional / 4) -
            g_sdl_buffer.load(std::memory_order_relaxed));
}

// The null device: device frames played since it started (console time at kOutRate).
double null_played() { return static_cast<double>(now() - g_null_start) * kOutRate / OS_TIMER_CLOCK; }

// The null device takes what it has played since the last call, keeping one period asked for ahead like a sound
// card's buffer (in the game thread: at every service, and when asked what is heard).
void null_catch_up() {
  static std::vector<int16_t> tmp;
  tmp.resize(static_cast<size_t>(g_null_period) * 2);
  const int64_t played = static_cast<int64_t>(null_played());
  while (g_dev_requested.load() < played + g_null_period) take(tmp.data(), g_null_period);
}

bool device_active() { return g_stream != nullptr || g_null_active; }

void one_frame() {
  int16_t lr32[kAxFrame * 2], lr48[kOutFrame * 2];
  detail::ax_frame(lr32);
  resample(lr32, lr48);
  g_frames++;
  if (g_capture) g_capture(lr48, kOutFrame);
  if (device_active()) {
    const size_t put = g_ring.write(lr48, kOutFrame);
    if (put < static_cast<size_t>(kOutFrame)) {
      g_dropped++;
      g_ring_lost += static_cast<int64_t>(kOutFrame - put);
    }
  }
}

}  // namespace

namespace detail {

void ensure_service() {
  if (g_service_registered) return;
  g_service_registered = true;
  init_kernel();
  add_service(&service);
}

}  // namespace detail

void use_null_device(int period_frames) {
  g_null_device = true;
  g_null_period = period_frames > 0 ? period_frames : 480;
}

void init(bool headless) {
  detail::ensure_service();
  if (g_initialized) return;  // the first call decides (the app, or AXInit with the port options)
  g_initialized = true;
  if (g_null_device) {
    g_null_active = true;
    g_null_start = now();
    log("audio: null device (%d frames per period)\n", g_null_period);
    return;
  }
  if (headless) return;
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    log("audio: unavailable (%s), running without sound\n", SDL_GetError());
    return;
  }
  if (open_stream() && !g_watching) {
    g_watching = SDL_AddEventWatch(device_watch, nullptr);  // check_output_device: a device came or went
  }
}

namespace {

// SDL's event watch: a playback device came or went (it may run on whichever thread SDL posts the event from: it only
// sets the flag; check_output_device on the game thread looks at the devices).
bool SDLCALL device_watch(void*, SDL_Event* e) {
  if ((e->type == SDL_EVENT_AUDIO_DEVICE_ADDED || e->type == SDL_EVENT_AUDIO_DEVICE_REMOVED) && !e->adevice.recording)
    g_devices_changed.store(true, std::memory_order_release);
  return true;
}

std::vector<detail::OutputDevice> connected_devices() {
  if (g_devices_for_test) return g_devices_for_test();
  std::vector<detail::OutputDevice> out;
  int count = 0;
  SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
  for (int i = 0; ids && i < count; i++) {
    const char* name = SDL_GetAudioDeviceName(ids[i]);
    out.push_back({ids[i], name ? name : ""});
  }
  SDL_free(ids);
  return out;
}

const char* name_of(SDL_AudioDeviceID id) {
  const char* n = SDL_GetAudioDeviceName(id);
  return n ? n : "?";
}

// The name of the device the stream plays on now (for the default: the device the system's default is now).
std::string playing_name() {
  if (!g_stream) return "no device";
  return name_of(SDL_GetAudioStreamDevice(g_stream));
}

OutputRoute route_for(SDL_AudioDeviceID on, bool open_failed) {
  if (g_device_name.empty()) return OutputRoute::system_default;
  if (on != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) return OutputRoute::chosen;
  return open_failed ? OutputRoute::default_open_failed : OutputRoute::default_instead;
}

// A stream on `target` (a playback device or the default), not started (SDL opens it paused): nullptr if it cannot
// be opened (SDL_GetError says why).
SDL_AudioStream* new_stream(SDL_AudioDeviceID target) {
  const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, kOutRate};
  return SDL_OpenAudioDeviceStream(target, &spec, device_callback, nullptr);
}

// The stream plays from now on: `s` (opened on `target`) replaces the old one. The old stream is destroyed first:
// after SDL_DestroyAudioStream returns its callback no longer runs, so the ring keeps a single reader; then the new
// one starts unless the sound is paused (the in-game menu, the window not in front). The ring keeps what was
// prepared: it plays on the new device.
void use_stream(SDL_AudioStream* s, SDL_AudioDeviceID target) {
  if (g_stream) {
    SDL_DestroyAudioStream(g_stream);
    g_switches++;
  }
  g_stream = s;
  g_open_on = target;
  if (g_volume != 1.0f) SDL_SetAudioStreamGain(g_stream, g_volume);
  SDL_AudioSpec dev_spec{};
  int dev_frames = 0;
  int64_t buffer = 0;
  if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(g_stream), &dev_spec, &dev_frames) && dev_frames > 0 &&
      dev_spec.freq > 0)
    buffer = static_cast<int64_t>(dev_frames) * kOutRate / dev_spec.freq;
  g_sdl_buffer.store(buffer, std::memory_order_relaxed);
  if (!g_paused) SDL_ResumeAudioStreamDevice(g_stream);
}

void note_failed(SDL_AudioDeviceID id) {
  g_failed = id;
  g_failed_tries++;
  g_retry_ns = g_failed_tries <= kRetries ? host_ns() + kRetryNs : -1;
}

// A device that came or went, or a new choice: the stream moves to where the chosen name says now (at the start: it
// opens there). Logs where the sound plays after every change.
enum class Why { start, choice, devices };

void follow_choice(Why why) {
  // the stall catcher's marker (docs/DIAGNOSTICS.md): SDL's device list and a move of the stream take SDL's device lock
  const fzgx::stall::Block blocked("audio device switch (SDL)");
  const bool start = g_stream == nullptr;
  const std::string& chosen = g_device_name;
  const std::vector<detail::OutputDevice> devices =
      chosen.empty() ? std::vector<detail::OutputDevice>() : connected_devices();
  bool listed = false;  // a device with the chosen name is connected
  for (const detail::OutputDevice& d : devices) listed = listed || d.name == chosen;
  // the chosen device is not connected: nothing to try again until it is (connected again, it gets a new series of
  // tries)
  if (!listed) g_failed = 0, g_failed_tries = 0, g_retry_ns = -1;
  const OutputRoute route_was = g_route;
  const SDL_AudioDeviceID was_on = g_open_on;
  const SDL_AudioDeviceID target = detail::choose_output_device(chosen, start ? 0 : g_open_on, devices, g_failed);
  // the session log: where the sound plays now - after every choice, at the start when it is not the chosen device,
  // after a device event when that changed
  const auto say = [&] {
    const bool moved = g_route != route_was || g_open_on != was_on;
    const bool tell =
        why == Why::choice || (why == Why::devices && moved) ||
        (why == Why::start && (g_route == OutputRoute::default_instead || g_route == OutputRoute::default_open_failed));
    if (!tell) return;
    const std::string name = g_route == OutputRoute::silent ? std::string("none") : playing_name();
    log("audio: output device now %s (%s%s)\n", name.c_str(), output_route_text().c_str(),
        why == Why::devices && g_route == OutputRoute::chosen ? ", connected now" : "");
  };
  if (!start && target == g_open_on) {  // it stays where it plays (a device of another name came or went, ...)
    if (g_route != OutputRoute::silent)
      g_route = route_for(g_open_on, listed && g_route == OutputRoute::default_open_failed);
    say();
    return;
  }
  if (SDL_AudioStream* s = new_stream(target)) {
    use_stream(s, target);
    if (target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) g_failed = 0, g_failed_tries = 0, g_retry_ns = -1;
    g_route = route_for(target, false);
  } else if (target != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
    // the chosen device is connected but does not open (e.g. Windows still sets it up): the default device plays
    // instead, and the chosen one is tried again (in kRetryNs, kRetries times; then at the next device event)
    log("audio: the chosen output device \"%s\" could not be opened (%s)%s\n", chosen.c_str(), SDL_GetError(),
        g_failed_tries < kRetries ? "; tried again in 2 s" : "; tried again when a device is connected");
    note_failed(target);
    if (start || g_open_on != SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      if (SDL_AudioStream* d = new_stream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK))
        use_stream(d, SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
    }
    if (g_stream && g_open_on == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) {
      g_route = OutputRoute::default_open_failed;
    } else if (start) {
      log("audio: cannot open the output device (%s), running without sound\n", SDL_GetError());
      return;
    } else {
      g_route = OutputRoute::silent;  // the old stream stays: its device is gone, nothing plays
    }
  } else if (start) {
    log("audio: cannot open the output device (%s), running without sound\n", SDL_GetError());
    return;
  } else {
    // the chosen device is gone and the default does not open either: the old stream stays (it plays nothing); tried
    // again at the next device event
    log("audio: the default output device could not be opened (%s)\n", SDL_GetError());
    g_route = OutputRoute::silent;
  }
  if (!start) note_take(g_dev_requested.load());  // (heard_out_frame: what the old device asked for counts as played)
  say();
}

// Opens the sound card's stream at the start (the player's choice of device, else the default) and starts it unless
// paused.
bool open_stream() {
  follow_choice(Why::start);
  return g_stream != nullptr;
}

}  // namespace

void shutdown() {
  if (g_null_active) {
    g_null_active = false;
    if (g_underruns || g_dropped)
      log("audio: %llu AX frames, %llu null device underruns, %llu frames dropped\n",
          static_cast<unsigned long long>(g_frames), static_cast<unsigned long long>(g_underruns),
          static_cast<unsigned long long>(g_dropped));
  }
  if (g_stream) {
    if (g_watching) SDL_RemoveEventWatch(device_watch, nullptr);
    g_watching = false;
    SDL_DestroyAudioStream(g_stream);
    g_stream = nullptr;
    g_open_on = 0;
    g_route = OutputRoute::none;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (g_underruns || g_dropped)
      log("audio: %llu AX frames, %llu device underruns, %llu frames dropped\n",
          static_cast<unsigned long long>(g_frames), static_cast<unsigned long long>(g_underruns),
          static_cast<unsigned long long>(g_dropped));
  }
  g_ring.clear();
  g_start_ticks = -1;
  g_initialized = false;
}

void service() {
  if (g_in_service || !detail::ax_initialized()) return;
  g_in_service = true;
  if (g_null_active) null_catch_up();
  if (g_null_active || (g_stream && !virtual_time())) {
    for (int n = 0; n < 8 && g_ring.fill() < g_target_fill; n++) one_frame();
  } else {
    const OSTime t = now();
    if (g_start_ticks < 0) g_start_ticks = t - kTicksPerFrame * static_cast<OSTime>(g_frames);
    OSTime due = (t - g_start_ticks) / kTicksPerFrame;
    if (due - static_cast<OSTime>(g_frames) > 64) {  // fell far behind (debugger, long stall): skip
      g_start_ticks = t - kTicksPerFrame * static_cast<OSTime>(g_frames);
      due = static_cast<OSTime>(g_frames);
    }
    while (static_cast<OSTime>(g_frames) < due) one_frame();
  }
  g_in_service = false;
}

void run_frames(int frames) {
  for (int i = 0; i < frames; i++) one_frame();
  g_start_ticks = -1;
}

void set_capture(std::function<void(const int16_t*, size_t)> sink) { g_capture = std::move(sink); }

void set_output_device(const std::string& name) {
  if (name == g_device_name) return;
  g_device_name = name;
  g_failed = 0, g_failed_tries = 0, g_retry_ns = -1;  // (a new choice: tried at once)
  if (!g_stream) return;                              // init() opens it
  // the running game: the stream moves to the new sound card (the ring keeps what was prepared)
  follow_choice(Why::choice);
}

void check_output_device() {
  if (!g_stream) return;  // headless, --null-audio, no sound card
  const bool changed = g_devices_changed.exchange(false, std::memory_order_acq_rel);
  const bool retry = g_retry_ns >= 0 && host_ns() >= g_retry_ns;
  if (!changed && !retry) return;
  if (g_device_name.empty()) return;         // the system's default: SDL moves the stream with it (no app code)
  if (retry) g_retry_ns = -1, g_failed = 0;  // the chosen device that did not open: once more
  if (changed) g_failed = 0;                 // a device came or went: the chosen one may open now
  follow_choice(Why::devices);
}

OutputRoute output_route() { return g_route; }

std::string output_route_text() {
  const std::string q = "\"" + g_device_name + "\"";
  switch (g_route) {
    case OutputRoute::none:
      return "no sound card";
    case OutputRoute::system_default:
      return "the system's default device";
    case OutputRoute::chosen:
      return "the chosen device";
    case OutputRoute::default_instead:
      return "the default device: the chosen " + q + " is not connected";
    case OutputRoute::default_open_failed:
      return "the default device: the chosen " + q + " could not be opened";
    case OutputRoute::silent:
      return "no sound: the chosen " + q + " is gone and no other device opens";
  }
  return "?";
}

namespace detail {

uint32_t choose_output_device(const std::string& chosen, uint32_t open_on, const std::vector<OutputDevice>& connected,
                              uint32_t not_now) {
  if (chosen.empty()) return kDefaultOutputDevice;
  uint32_t last = kDefaultOutputDevice;
  for (const OutputDevice& d : connected) {
    if (d.name != chosen) continue;
    if (d.id == open_on) return open_on;  // it plays there: it stays
    if (d.id != not_now) last = d.id;     // (the last one: the start has always chosen it)
  }
  return last;
}

void set_output_devices_for_test(std::function<std::vector<OutputDevice>()> list) {
  g_devices_for_test = std::move(list);
  g_devices_changed.store(true, std::memory_order_release);
}

int64_t device_frames_requested() { return g_dev_requested.load(); }

}  // namespace detail

void set_paused(bool paused) {
  if (paused == g_paused) return;
  g_paused = paused;
  if (!g_stream) return;
  const fzgx::stall::Block blocked("audio device pause / resume (SDL)");
  if (paused) {
    SDL_PauseAudioStreamDevice(g_stream);
  } else {
    // what the device has played goes on from its last take (heard_out_frame: no time passed while paused)
    note_take(g_dev_played.load(std::memory_order_relaxed));
    SDL_ResumeAudioStreamDevice(g_stream);
  }
}

void set_output_latency_ms(int ms) { g_target_fill = static_cast<size_t>(std::clamp(ms, 20, 250)) * kOutRate / 1000; }

void set_volume(float volume) {
  g_volume = std::clamp(volume, 0.0f, 1.0f);
  const fzgx::stall::Block blocked("audio volume (SDL)");
  if (g_stream) SDL_SetAudioStreamGain(g_stream, g_volume);
}

float volume() { return g_volume; }

std::vector<std::string> output_devices() {
  std::vector<std::string> out;
  if (!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO)) return out;
  int count = 0;
  SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
  for (int i = 0; ids && i < count; i++)
    if (const char* name = SDL_GetAudioDeviceName(ids[i])) out.emplace_back(name);
  SDL_free(ids);
  return out;
}

uint64_t frames_run() { return g_frames; }

bool output_device_active() { return device_active(); }

OutputInfo output_info() {
  OutputInfo o;
  o.sound_card = g_stream != nullptr;
  o.null_device = g_null_active;
  o.underruns = g_underruns;
  o.dropped = g_dropped;
  o.route = g_route;
  o.switches = g_switches;
  if (g_null_active) {
    o.device_rate = kOutRate;
    o.device_channels = 2;
    o.device_buffer_frames = g_null_period;
  } else if (g_stream) {
    // (once a second from the session log's checks, on the game thread: SDL's device lock)
    const fzgx::stall::Block blocked("audio device information (SDL)");
    const SDL_AudioDeviceID dev = SDL_GetAudioStreamDevice(g_stream);
    if (const char* name = SDL_GetAudioDeviceName(dev)) o.device = name;
    SDL_AudioSpec spec{};
    int frames = 0;
    if (SDL_GetAudioDeviceFormat(dev, &spec, &frames)) {
      o.device_rate = spec.freq;
      o.device_channels = spec.channels;
      o.device_buffer_frames = frames;
    }
  }
  if (o.sound_card || o.null_device) {
    o.latency_ms = 1000.0 * static_cast<double>(g_target_fill) / kOutRate +
                   (o.device_rate > 0 ? 1000.0 * o.device_buffer_frames / o.device_rate : 0.0);
  }
  return o;
}

double heard_out_frame() {
  const double produced = static_cast<double>(g_frames) * kOutFrame;
  if (!device_active()) return produced;
  double played;
  if (g_null_active) {
    null_catch_up();
    played = null_played();
  } else {
    const int64_t t = g_dev_take_ns.load(std::memory_order_acquire);
    if (t < 0) return 0.0;
    played = static_cast<double>(g_dev_played.load(std::memory_order_relaxed)) +
             static_cast<double>(host_ns() - t) * kOutRate * 1e-9;
  }
  const int64_t requested = g_dev_requested.load(), taken = g_dev_taken.load();
  played = std::min(played, static_cast<double>(requested));
  // minus the silence the device inserted, plus the frames that never reached the ring
  double heard = played - static_cast<double>(requested - taken) + static_cast<double>(g_ring_lost.load());
  heard = std::max(0.0, std::min(heard, produced));
  static double last = 0.0;  // never backwards (the estimate jumps a little at each take)
  if (heard < last) heard = std::min(last, produced);
  last = heard;
  return heard;
}

bool trace_on() {
  static const bool on = [] {
    const char* e = std::getenv("FZGX_AUDIO_TRACE");
    return e && e[0] && e[0] != '0';
  }();
  return on;
}

void trace(const char* fmt, ...) {
  if (!trace_on()) return;
  std::fprintf(stderr, "[audio %8.3f] ", static_cast<double>(g_frames) * 0.005);
  va_list ap;
  va_start(ap, fmt);
  std::vfprintf(stderr, fmt, ap);
  va_end(ap);
}

}  // namespace fzgx::port::audio
