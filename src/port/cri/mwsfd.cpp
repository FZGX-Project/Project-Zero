// Native CRI Sofdec player (include/cri/cri_mwsfd.h): the .sfd movies of the movie module (fze.movie.rel).
//
// An .sfd file is an MPEG-1 system stream: pack and system headers, then PES packets of one MPEG-1 video stream
// (0xE0), one ADX audio stream (0xC0: the payloads in order form an ADX file) and private stream 2 (0xBF: CRI's
// text tags; the "SFV:TOP" tag holds the frame rate x 1000 and the number of frames). The player reads the file
// through the DVD API in 64 KB chunks, demuxes it, decodes the video with pl_mpeg (third_party/pl_mpeg) and the
// audio with the port's ADX decoder (cri_codec) into a PCM FIFO, which the AX frame mixer resamples to 32 kHz and
// adds to the main bus (like an ADXT stream). Everything but the mixing runs on the game side (mwPlyGetCurFrm,
// once per game frame), so the mixer only reads the FIFO.
//
// The video of the game's movies is MPEG-1 with an 11-bit intra DC precision (an MPEG-2 feature), which TMPGEnc
// signals with the tag "IDCPREC" in the user data of the sequence header. CRI's decoder honours it (any non-zero
// value: 11 bits; the string and its use are in fze.movie_module.rel) and so does this player, through a small
// extension of pl_mpeg (plm_video_set_intra_dc_precision).
//
// The movie clock is the movie's audio at the speaker when the picture is presented: mwPlyGetCurFrm looks ahead to
// the next retrace (vi::next_retrace_time, when the frame the game draws now is presented) and asks the audio output
// which output frame will be at the speaker then (audio::heard_out_frame: with a sound card the mixer runs ~60 ms
// ahead of the speaker); the marks the mixer leaves for every AX frame (the movie position it started at, how much it
// mixed) turn that into the movie position. Without a device the speaker is the mixer. Without audio, or after its
// end, the clock is the retrace count. mwPlyGetCurFrm hands out the frame whose time has come (decoding and skipping
// the ones the game was too late for) or none; mwPlyFxCnvFrmY84C44 writes the frame into the game's GX textures
// (luma I8 in 8x4 tiles, chroma IA8 in 4x4 tiles with alpha = Cb and intensity = Cr, which is what the movie
// module's TEV stages expect).
//
// Development: set_movie_sync_log (fzgx --movie-sync FILE, cri_port.h) writes a line per presented frame of a movie
// (the frame on the screen against the movie audio at the speaker) and a summary per movie; see docs/AUDIO.md
// "Checking movie A/V sync".
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "audio/audio_port.h"
#include "cri/cri_mwsfd.h"
#include "cri_codec.h"
#include "cri_port.h"
#include "dolphin/dvd.h"
#include "dolphin/vi.h"
#include "mwsfd_internal.h"
#include "pl_mpeg.h"
#include "port.h"
#include "vi/vi_port.h"

namespace cri = fzgx::port::cri;

namespace {

constexpr u32 kChunk = 64 * 1024;           // bytes per DVD read
constexpr u32 kAudioSearchBytes = 1 << 20;  // a movie whose first MB has no audio packet is silent
constexpr size_t kVideoHeadBytes = 4096;    // video bytes searched for the "IDCPREC" user data
constexpr double kAudioAhead = 0.5;         // seconds of PCM decoded ahead of the mixer
constexpr size_t kFifoFrames = 1 << 16;     // PCM FIFO capacity (frames at the movie's audio rate)
constexpr int kTaps = 16;                   // resampler taps
constexpr int kPhases = 128;
constexpr int kMarks = 1024;       // AX frames of mixer marks kept (5.12 s, more than any output latency)
constexpr double kOutDelay = 8.0;  // the 32 -> 48 kHz output resampler's delay (AX samples, output.cpp)

constexpr u8 kStreamVideo = 0xE0;
constexpr u8 kStreamAudio = 0xC0;
constexpr u8 kStreamPrivate2 = 0xBF;

enum class Clock { kNone, kAudio, kRetrace };

// What the mixer did in one AX frame for a movie: the movie position it started at, the samples it mixed.
struct Mark {
  s64 ax = -1;  // AX frame number (audio::frames_run while it was mixed)
  u64 pos = 0;  // resampler position at its start (input frames, 32.32 fixed point)
  s32 mixed = 0;
};

// The A/V sync log of one movie (set_movie_sync_log).
struct SyncStats {
  s64 presents = 0, in_frame = 0;
  double sum = 0, min = 1e9, max = -1e9;
  double sx = 0, sy = 0, sxx = 0, sxy = 0;  // offset against the audio time (drift)
  double first_ms = -1, sound_ms = -1;      // first presented frame, first present with the movie audio heard
  s32 last_frame = -1;
  double last_new_ms = 0, last_ms = 0;  // when the last new frame was presented, the last present
};

}  // namespace

struct SofdecPlayer : MwsfdPly {
  // file and demuxer
  DVDFileInfo fi{};
  bool file_open = false;
  u32 file_off = 0;    // next byte of the file to read
  std::vector<u8> in;  // bytes read but not demuxed yet: in[in_pos..]
  size_t in_pos = 0;
  bool stream_end = false;  // everything is demuxed (end of file or program end code)
  u32 demuxed = 0;          // bytes demuxed (for the audio search)

  // video
  plm_buffer_t* vbuf = nullptr;
  plm_video_t* video = nullptr;
  plm_frame_t* frame = nullptr;  // the newest decoded frame (pl_mpeg's memory, valid until the next decode)
  s32 decoded = 0;               // frames decoded so far (display order)
  bool video_end = false;
  bool wrote_video = false;  // set by demux_packet when it added video data
  std::vector<u8> vhead;     // the first bytes of the video stream (sequence header and its user data)

  // CRI tags
  s32 total_frames = -1;
  s32 fps1000 = 29970;

  // audio
  bool audio_stream = false;  // the movie has an ADX stream
  std::vector<u8> abytes;     // compressed audio: abytes[apos..] not decoded yet
  size_t apos = 0;
  bool ahdr_ok = false, adec_done = false;
  cri::StreamHeader ahdr;
  cri::AdxDecoder adx;
  u32 asample = 0;  // index of the next decoded sample
  std::vector<f32> fifo;
  u64 fifo_read = 0, fifo_write = 0;
  u64 pos = 0, step = 0;  // resampler: position in input frames (32.32 fixed point) and its step
  bool audio_finished = false;
  f32 kernel[kPhases][kTaps];
  Mark marks[kMarks];   // indexed by AX frame % kMarks
  s64 first_mark = -1;  // the AX frame of the first mark of this movie

  std::string fname;
  SyncStats sync;

  // playback
  s32 stat = MWSFD_PLY_STAT_STOP;
  bool paused = false;
  bool started = false;  // the first frame was handed out: the clock and the audio run
  s32 volume = 0;
  f32 gain = 1.0f;
  s32 shown = -1;  // the frame last handed out
  Clock clock = Clock::kNone;
  double base_time = 0.0;  // retrace clock: time at base_retrace
  u32 base_retrace = 0;
};

namespace {

const MwsfdPlyIf kPlayerIf = {
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    [](MWPLY ply) {  // Destroy
      mwsfd_destroy(static_cast<SofdecPlayer*>(ply));
    },
    [](MWPLY ply, const char* fname) { mwsfd_start(static_cast<SofdecPlayer*>(ply), fname); },
    [](MWPLY ply) { mwsfd_stop(static_cast<SofdecPlayer*>(ply)); },
    [](MWPLY ply) -> s32 { return static_cast<SofdecPlayer*>(ply)->stat; },
    nullptr,
    [](MWPLY ply, s32 sw) { mwsfd_pause(static_cast<SofdecPlayer*>(ply), sw != 0); },
    [](MWPLY ply, s32 vol) {
      auto* p = static_cast<SofdecPlayer*>(ply);
      p->volume = vol;
      p->gain = vol <= -960 ? 0.0f : static_cast<f32>(std::pow(10.0, vol / 200.0));
    },
};

std::vector<SofdecPlayer*> g_players;
bool g_mixer_added = false;
f32 g_vhz = 59.94f;
FILE* g_sync_log = nullptr;

// ---- file reading and demuxing -------------------------------------------------------------------

// Makes `n` bytes available at in[in_pos..]; false if the file has fewer left.
bool need(SofdecPlayer* p, size_t n) {
  while (p->in.size() - p->in_pos < n) {
    if (!p->file_open || p->file_off >= p->fi.length) return false;
    if (p->in_pos > 0) {  // drop demuxed bytes
      p->in.erase(p->in.begin(), p->in.begin() + static_cast<std::ptrdiff_t>(p->in_pos));
      p->in_pos = 0;
    }
    const u32 len = std::min<u32>(kChunk, p->fi.length - p->file_off);
    const size_t at = p->in.size();
    p->in.resize(at + len);
    // (DVDReadPrio has a safe point: the audio mixer may run here, it only reads the PCM FIFO)
    if (DVDReadPrio(&p->fi, p->in.data() + at, static_cast<s32>(len), static_cast<s32>(p->file_off), 2) !=
        static_cast<s32>(len)) {
      p->in.resize(at);
      fzgx::port::log("Sofdec: read error\n");
      p->file_off = p->fi.length;
      return false;
    }
    p->file_off += len;
  }
  return true;
}

// The "SFV:TOP" tag of a private stream 2 packet: "...SFV:TOP\0" fields "\0"-separated, one of them "V<fps x 1000>"
// (with a leading digit in the files of the game: "0V029970") and the next one the number of frames.
void parse_tags(SofdecPlayer* p, const u8* data, size_t n) {
  std::vector<std::string> tokens;
  std::string cur;
  for (size_t i = 0; i < n; i++) {
    const char c = static_cast<char>(data[i]);
    if (c == '\0') {
      if (!cur.empty()) tokens.push_back(cur);
      cur.clear();
    } else if (c != ' ') {
      cur += c;
    }
  }
  for (size_t i = 0; i < tokens.size(); i++) {
    if (tokens[i] != "SFV:TOP") continue;
    for (size_t j = i + 1; j + 1 < tokens.size() && j < i + 8; j++) {
      const std::string& t = tokens[j];
      const size_t v = t.find('V');
      if (v == std::string::npos || v > 1 || t.size() <= v + 1 ||
          t.find_first_not_of("0123456789", v + 1) != std::string::npos)
        continue;
      const std::string& next = tokens[j + 1];
      if (next.empty() || next.find_first_not_of("0123456789") != std::string::npos) continue;
      p->fps1000 = std::atoi(t.c_str() + v + 1);
      p->total_frames = std::atoi(next.c_str());
      return;
    }
  }
}

// The intra DC precision of the video (0..3 for 8..11 bits) from the TMPGEnc user data of the sequence header:
// "IDCPREC" and a zero byte, 8 digits (the length of the value), 8 digits (the value). CRI's MPEG decoder switches to
// its 11-bit routine for any non-zero value.
int intra_dc_precision(const std::vector<u8>& head) {
  static const char kTag[] = "IDCPREC";
  for (size_t i = 0; i + 0x18 <= head.size(); i++) {
    if (std::memcmp(head.data() + i, kTag, 7) != 0) continue;
    const std::string value(reinterpret_cast<const char*>(head.data() + i + 0x10), 8);
    return std::strtoul(value.c_str(), nullptr, 16) != 0 ? 3 : 0;
  }
  return 0;
}

// The payload of a video/audio PES packet (MPEG-1 or MPEG-2 header) in [q, end); false if malformed.
bool pes_payload(const u8*& q, const u8* end) {
  if (q < end && (q[0] & 0xC0) == 0x80) {  // MPEG-2 PES header
    if (end - q < 3 || end - q < 3 + q[2]) return false;
    q += 3 + q[2];
    return true;
  }
  while (q < end && *q == 0xFF) q++;           // stuffing
  if (q < end && (*q & 0xC0) == 0x40) q += 2;  // STD buffer size
  if (q >= end) return q == end;
  if ((*q & 0xF0) == 0x20) {
    q += 5;  // PTS
  } else if ((*q & 0xF0) == 0x30) {
    q += 10;  // PTS + DTS
  } else if (*q == 0x0F) {
    q += 1;
  } else {
    return false;
  }
  return q <= end;
}

// Demuxes the next pack header or packet. False at the end of the stream.
bool demux_packet(SofdecPlayer* p) {
  if (p->stream_end) return false;
  for (;;) {
    if (!need(p, 4)) {
      p->stream_end = true;
      return false;
    }
    const u8* s = p->in.data() + p->in_pos;
    if (s[0] == 0 && s[1] == 0 && s[2] == 1 && s[3] >= 0xB9) break;
    p->in_pos++;  // lost sync: look for the next start code
    p->demuxed++;
  }
  const u8 id = p->in[p->in_pos + 3];
  size_t size;
  if (id == 0xB9) {  // program end
    p->in_pos += 4;
    p->stream_end = true;
    return false;
  }
  if (id == 0xBA) {  // pack header
    if (!need(p, 14)) {
      p->stream_end = true;
      return false;
    }
    const u8* s = p->in.data() + p->in_pos;
    size = (s[4] & 0xC0) == 0x40 ? 14 + (s[13] & 7) : 12;  // MPEG-2 / MPEG-1
  } else {
    if (!need(p, 6)) {
      p->stream_end = true;
      return false;
    }
    const u8* s = p->in.data() + p->in_pos;
    size = 6 + (static_cast<size_t>(s[4]) << 8 | s[5]);
  }
  if (!need(p, size)) {
    p->stream_end = true;
    return false;
  }
  const u8* s = p->in.data() + p->in_pos;
  const u8* q = s + 6;
  const u8* end = s + size;
  if (id == kStreamVideo && pes_payload(q, end) && q < end) {
    plm_buffer_write(p->vbuf, const_cast<u8*>(q), static_cast<size_t>(end - q));
    p->wrote_video = true;
    if (p->vhead.size() < kVideoHeadBytes)
      p->vhead.insert(p->vhead.end(), q,
                      q + std::min<size_t>(static_cast<size_t>(end - q), kVideoHeadBytes - p->vhead.size()));
  } else if (id == kStreamAudio && pes_payload(q, end) && q < end) {
    if (!p->audio_stream && p->demuxed < kAudioSearchBytes) p->audio_stream = true;
    if (p->audio_stream) p->abytes.insert(p->abytes.end(), q, end);
  } else if (id == kStreamPrivate2 && p->total_frames < 0) {
    parse_tags(p, q, static_cast<size_t>(end - q));
  }
  p->in_pos += size;
  p->demuxed += static_cast<u32>(size);
  return true;
}

// pl_mpeg asks for more video data: demux until a video packet came (or the stream ended).
void load_video(plm_buffer_t* buf, void* user) {
  auto* p = static_cast<SofdecPlayer*>(user);
  p->wrote_video = false;
  while (!p->wrote_video) {
    if (!demux_packet(p)) {
      plm_buffer_signal_end(buf);
      return;
    }
  }
}

// ---- audio -------------------------------------------------------------------------------------

void build_kernel(SofdecPlayer* p) {
  const f64 ratio = static_cast<f64>(p->ahdr.rate) / fzgx::port::audio::kAxRate;
  p->step = static_cast<u64>(ratio * 4294967296.0);
  const f64 fc = (ratio > 1.0 ? 1.0 / ratio : 1.0) * 0.90;  // cut-off relative to the input Nyquist
  for (int ph = 0; ph < kPhases; ph++) {
    const f64 frac = static_cast<f64>(ph) / kPhases;
    f64 sum = 0, w[kTaps];
    for (int t = 0; t < kTaps; t++) {
      const f64 x = (t - (kTaps / 2 - 1)) - frac;
      const f64 a = 3.141592653589793 * fc * x;
      const f64 sinc = std::fabs(a) < 1e-9 ? 1.0 : std::sin(a) / a;
      const f64 r = x / (kTaps / 2.0);
      const f64 win = std::fabs(r) >= 1.0 ? 0.0 : 0.5 + 0.5 * std::cos(3.141592653589793 * r);
      w[t] = sinc * win;
      sum += w[t];
    }
    for (int t = 0; t < kTaps; t++) p->kernel[ph][t] = static_cast<f32>(w[t] / sum);
  }
}

u64 fifo_frames(const SofdecPlayer* p) { return p->fifo_write - p->fifo_read; }

// Decodes one ADX block group into the FIFO; false if it needs more compressed data or the audio is done.
bool decode_audio(SofdecPlayer* p) {
  if (p->adec_done) return false;
  if (!p->ahdr_ok) {
    const size_t avail = p->abytes.size();
    if (avail < 0x200 && !p->stream_end) return false;
    if (!cri::parse_header(p->abytes.data(), avail, p->ahdr) || p->ahdr.codec != cri::Codec::kAdx ||
        p->ahdr.channels < 1 || p->ahdr.channels > 2 || p->ahdr.rate == 0 || p->ahdr.data_offset > avail) {
      fzgx::port::log("Sofdec: unsupported audio stream\n");
      p->audio_stream = false;
      p->adec_done = true;
      return false;
    }
    p->ahdr_ok = true;
    p->apos = p->ahdr.data_offset;
    p->adx.reset(p->ahdr);
    p->fifo.assign(kFifoFrames * 2, 0.0f);
    build_kernel(p);
  }
  const size_t group = p->adx.group_bytes();
  if (p->abytes.size() - p->apos < group) {
    if (p->stream_end) p->adec_done = true;
    return false;
  }
  if (fifo_frames(p) + cri::AdxDecoder::kSamplesPerBlock > kFifoFrames) return false;
  int16_t pcm[cri::AdxDecoder::kSamplesPerBlock * 2];
  if (!p->adx.decode_group(p->abytes.data() + p->apos, pcm)) {  // end marker
    p->adec_done = true;
    return false;
  }
  p->apos += group;
  u32 n = cri::AdxDecoder::kSamplesPerBlock;
  if (p->asample + n > p->ahdr.total_samples)
    n = p->ahdr.total_samples > p->asample ? p->ahdr.total_samples - p->asample : 0;
  const int ch = p->ahdr.channels;
  for (u32 i = 0; i < n; i++) {
    const size_t at = static_cast<size_t>(p->fifo_write % kFifoFrames) * 2;
    p->fifo[at] = pcm[i * ch];
    p->fifo[at + 1] = pcm[i * ch + (ch > 1 ? 1 : 0)];
    p->fifo_write++;
  }
  p->asample += cri::AdxDecoder::kSamplesPerBlock;
  if (p->asample >= p->ahdr.total_samples) p->adec_done = true;
  if (p->apos > (1u << 20) && p->apos > p->abytes.size() / 2) {  // drop decoded bytes
    p->abytes.erase(p->abytes.begin(), p->abytes.begin() + static_cast<std::ptrdiff_t>(p->apos));
    p->apos = 0;
  }
  return true;
}

// Keeps kAudioAhead seconds of PCM in the FIFO (demuxing as much as that needs).
void pump_audio(SofdecPlayer* p) {
  if (!p->audio_stream) return;
  for (;;) {
    if (p->adec_done) return;
    if (p->ahdr_ok && static_cast<double>(fifo_frames(p)) >= kAudioAhead * p->ahdr.rate) return;
    if (decode_audio(p)) continue;
    if (p->adec_done || !p->audio_stream) return;
    if (p->ahdr_ok && fifo_frames(p) + cri::AdxDecoder::kSamplesPerBlock > kFifoFrames) return;
    if (!demux_packet(p) && p->abytes.size() - p->apos < (p->ahdr_ok ? p->adx.group_bytes() : 1)) {
      decode_audio(p);  // marks the end
      return;
    }
  }
}

f32 fifo_at(const SofdecPlayer* p, s64 frame, int ch) {
  if (frame < static_cast<s64>(p->fifo_read) || frame >= static_cast<s64>(p->fifo_write)) return 0.0f;
  return p->fifo[static_cast<size_t>(frame % static_cast<s64>(kFifoFrames)) * 2 + ch];
}

// AX frame mixer: adds the audio of every playing movie to the main bus, and leaves a mark per AX frame for the
// clock.
void mix_movies(int32_t* l, int32_t* r, int n) {
  const s64 ax = static_cast<s64>(fzgx::port::audio::frames_run());  // the AX frame being mixed
  for (SofdecPlayer* p : g_players) {
    if (!p->started || p->stat != MWSFD_PLY_STAT_PLAYING || !p->ahdr_ok) continue;
    Mark& mark = p->marks[ax % kMarks];
    mark.ax = ax;
    mark.pos = p->pos;
    mark.mixed = 0;
    if (p->first_mark < 0) p->first_mark = ax;
    if (p->paused || p->audio_finished) continue;
    int i = 0;
    for (; i < n; i++) {
      const s64 ip = static_cast<s64>(p->pos >> 32);
      if (ip + kTaps / 2 >= static_cast<s64>(p->fifo_write)) {
        if (p->adec_done && ip >= static_cast<s64>(p->fifo_write)) p->audio_finished = true;
        if (!p->adec_done || p->audio_finished) break;  // underrun (the clock waits) or the end
      }
      const f32* k = p->kernel[(p->pos >> 25) & (kPhases - 1)];
      f32 al = 0.0f, ar = 0.0f;
      for (int t = 0; t < kTaps; t++) {
        const s64 f = ip + t - (kTaps / 2 - 1);
        al += k[t] * fifo_at(p, f, 0);
        ar += k[t] * fifo_at(p, f, 1);
      }
      l[i] += static_cast<int32_t>(al * p->gain);
      r[i] += static_cast<int32_t>(ar * p->gain);
      p->pos += p->step;
    }
    mark.mixed = i;
    const s64 keep = static_cast<s64>(p->pos >> 32) - kTaps;
    if (keep > static_cast<s64>(p->fifo_read))
      p->fifo_read = static_cast<u64>(std::min<s64>(keep, static_cast<s64>(p->fifo_write)));
  }
}

// ---- the clock -------------------------------------------------------------------------------------

double retrace_seconds(u32 from) { return static_cast<double>(VIGetRetraceCount() - from) / g_vhz; }

// Seconds until the picture the game draws now is presented: the next retrace.
double present_ahead() {
  const OSTime period = OSTime(OS_TIMER_CLOCK) * 1001 / 60000;
  const OSTime d = std::clamp<OSTime>(fzgx::port::vi::next_retrace_time() - fzgx::port::now(), 0, period);
  return static_cast<double>(d) / OS_TIMER_CLOCK;
}

// The movie's audio position (input frames, 32.32 fixed point) at the speaker `ahead` seconds from now: the output
// frame at the speaker then (through the output resampler and its delay) is an AX sample whose frame's mark gives the
// position. Past what the mixer has mixed (no device: the speaker is the mixer), the position goes on at the audio
// rate while the mixer plays the movie.
u64 heard_pos(const SofdecPlayer* p, double ahead) {
  namespace audio = fzgx::port::audio;
  const double s = audio::heard_out_frame() * (static_cast<double>(audio::kAxRate) / audio::kOutRate) - kOutDelay +
                   ahead * audio::kAxRate;
  const s64 frames = static_cast<s64>(audio::frames_run());
  const double produced = static_cast<double>(frames) * audio::kAxFrame;
  if (p->first_mark < 0) return 0;  // nothing mixed yet
  if (s >= produced) {
    if (frames < 1) return p->pos;
    const Mark& last = p->marks[(frames - 1) % kMarks];
    if (last.ax != frames - 1 || last.mixed < audio::kAxFrame) return p->pos;  // paused, ended, starved
    return p->pos + static_cast<u64>((s - produced) * static_cast<double>(p->step));
  }
  const s64 f = static_cast<s64>(std::floor(s / audio::kAxFrame));
  if (f < p->first_mark) return 0;
  const Mark& m = p->marks[f % kMarks];
  if (m.ax != f) return p->pos;  // older than the marks (cannot happen with the output latencies of the devices)
  const s32 off = std::min(static_cast<s32>(s - static_cast<double>(f) * audio::kAxFrame), m.mixed);
  return m.pos + static_cast<u64>(off) * p->step;
}

double pos_seconds(const SofdecPlayer* p, u64 pos) { return static_cast<double>(pos) / 4294967296.0 / p->ahdr.rate; }

// The movie time at the speaker `ahead` seconds from now.
double movie_time(SofdecPlayer* p, double ahead) {
  if (p->clock == Clock::kAudio) {
    const u64 h = heard_pos(p, ahead);
    if (!p->audio_finished || h < p->pos) return pos_seconds(p, h);
    // the audio is over (heard to its end then): the retraces go on from its end
    p->base_time = pos_seconds(p, p->pos) - ahead;
    p->base_retrace = VIGetRetraceCount();
    p->clock = Clock::kRetrace;
  }
  return (p->paused ? p->base_time : p->base_time + retrace_seconds(p->base_retrace)) + ahead;
}

// The movie time at the speaker now.
double heard_time(const SofdecPlayer* p) {
  if (p->clock == Clock::kAudio) return pos_seconds(p, heard_pos(p, 0.0));
  return p->paused ? p->base_time : p->base_time + retrace_seconds(p->base_retrace);
}

// ---- A/V sync log (development) ---------------------------------------------------------------------------------

double now_ms() { return static_cast<double>(fzgx::port::now()) * 1000.0 / OS_TIMER_CLOCK; }

// After each presentation: the movie frame on the screen against the movie audio at the speaker.
void sync_on_present() {
  if (!g_sync_log) return;
  namespace audio = fzgx::port::audio;
  for (SofdecPlayer* p : g_players) {
    if (!p->started || p->shown < 0 || p->stat != MWSFD_PLY_STAT_PLAYING) continue;
    const double fps = p->fps1000 / 1000.0;
    const double heard = heard_time(p);
    const double offset = (heard - (p->shown + 0.5) / fps) * 1000.0;  // > 0: the picture is late
    const bool in_frame = static_cast<s32>(std::floor(heard * fps + 1e-9)) == p->shown;
    const double latency = (static_cast<double>(audio::frames_run()) * audio::kOutFrame - audio::heard_out_frame()) *
                           1000.0 / audio::kOutRate;
    const double t = now_ms();
    SyncStats& st = p->sync;
    if (st.first_ms < 0) st.first_ms = t;
    if (st.sound_ms < 0 && p->clock == Clock::kAudio && heard > 0.0) st.sound_ms = t;
    if (p->shown != st.last_frame) {
      st.last_frame = p->shown;
      st.last_new_ms = t;
    }
    st.last_ms = t;
    st.presents++;
    st.in_frame += in_frame ? 1 : 0;
    st.sum += offset;
    st.min = std::min(st.min, offset);
    st.max = std::max(st.max, offset);
    st.sx += heard;
    st.sy += offset;
    st.sxx += heard * heard;
    st.sxy += heard * offset;
    std::fprintf(g_sync_log, "%.3f,%s,%d,%.4f,%.2f,%d,%.2f,%s\n", t, p->fname.c_str(), p->shown, heard, offset,
                 in_frame ? 1 : 0, latency, p->clock == Clock::kAudio ? "audio" : "retrace");
  }
}

// The summary of a movie (when it stops or ends).
void sync_summary(SofdecPlayer* p, const char* how) {
  SyncStats& st = p->sync;
  if (!g_sync_log || st.presents == 0) return;
  const double n = static_cast<double>(st.presents);
  const double den = n * st.sxx - st.sx * st.sx;
  const double slope = den > 1e-9 ? (n * st.sxy - st.sx * st.sy) / den : 0.0;  // ms of offset per second of movie
  char line[512];
  std::snprintf(line, sizeof line,
                "Sofdec sync %s (%s): %lld presents, frames 0..%d of %d, offset mean %.1f ms (min %.1f, max %.1f; "
                "> 0 = picture late), right frame %.1f %%, drift %.2f ms/min, first sound %.0f ms after the first "
                "picture, last new frame %.0f ms before the %s\n",
                p->fname.c_str(), p->ahdr_ok ? "audio clock" : "retrace clock", static_cast<long long>(st.presents),
                st.last_frame, p->total_frames, st.sum / n, st.min, st.max, 100.0 * st.in_frame / n, slope * 60.0,
                st.sound_ms < 0 ? -1.0 : st.sound_ms - st.first_ms, now_ms() - st.last_new_ms, how);
  std::fprintf(g_sync_log, "# %s", line);
  std::fflush(g_sync_log);
  fzgx::port::log("%s", line);
  st = SyncStats{};
}

void free_stream(SofdecPlayer* p) {
  if (p->video) plm_video_destroy(p->video);  // destroys vbuf too
  p->video = nullptr;
  p->vbuf = nullptr;
  p->frame = nullptr;
  if (p->file_open) DVDClose(&p->fi);
  p->file_open = false;
  p->in.clear();
  p->in_pos = 0;
  p->vhead.clear();
  p->abytes.clear();
  p->apos = 0;
  p->fifo.clear();
}

void reset_stream(SofdecPlayer* p) {
  free_stream(p);
  p->file_off = 0;
  p->stream_end = false;
  p->demuxed = 0;
  p->decoded = 0;
  p->video_end = false;
  p->total_frames = -1;
  p->fps1000 = 29970;
  p->audio_stream = false;
  p->ahdr_ok = p->adec_done = p->audio_finished = false;
  p->asample = 0;
  p->fifo_read = p->fifo_write = 0;
  p->pos = 0;
  p->started = false;
  p->shown = -1;
  p->clock = Clock::kNone;
  p->base_time = 0.0;
  p->base_retrace = 0;
  for (Mark& m : p->marks) m = Mark{};
  p->first_mark = -1;
}

}  // namespace

namespace fzgx::port::cri {

void set_movie_sync_log(const std::string& path) {
  if (g_sync_log || path.empty()) return;
  g_sync_log = std::fopen(path.c_str(), "w");
  if (!g_sync_log) {
    log("Sofdec: cannot write %s\n", path.c_str());
    return;
  }
  std::fprintf(g_sync_log,
               "# host_ms,movie,frame,audio_s,offset_ms,right_frame,output_latency_ms,clock  (offset = audio time at "
               "the speaker - middle of the frame on the screen; > 0: the picture is late)\n");
  vi::add_present_observer(&sync_on_present);
}

int movie_player_count() { return static_cast<int>(g_players.size()); }

}  // namespace fzgx::port::cri

// ---- the player (also used by the tests through mwsfd_internal.h) -----------------------------------

void mwsfd_stop(SofdecPlayer* p) {
  if (p->stat != MWSFD_PLY_STAT_STOP) fzgx::port::audio::trace("Sofdec stop\n");
  if (p->stat == MWSFD_PLY_STAT_PLAYING) {  // the session log: stopped before its end
    fzgx::port::log("Sofdec: movie %s stopped at frame %d of %d\n", p->fname.c_str(), p->shown < 0 ? 0 : p->shown,
                    p->total_frames);
  }
  sync_summary(p, "stop");
  reset_stream(p);
  p->stat = MWSFD_PLY_STAT_STOP;
}

void mwsfd_destroy(SofdecPlayer* p) {
  mwsfd_stop(p);
  g_players.erase(std::remove(g_players.begin(), g_players.end(), p), g_players.end());
  delete p;
}

void mwsfd_pause(SofdecPlayer* p, bool on) {
  if (p->paused == on) return;
  if (p->clock == Clock::kRetrace) {
    if (on) {
      p->base_time += retrace_seconds(p->base_retrace);
    } else {
      p->base_retrace = VIGetRetraceCount();
    }
  }
  p->paused = on;
}

void mwsfd_start(SofdecPlayer* p, const char* fname) {
  mwsfd_stop(p);
  if (!fname || !DVDOpen(fname, &p->fi)) {
    fzgx::port::log("Sofdec: cannot open %s\n", fname ? fname : "(null)");
    p->stat = MWSFD_PLY_STAT_ERROR;
    return;
  }
  p->file_open = true;
  p->fname = fname;
  p->stat = MWSFD_PLY_STAT_PREP;
  p->vbuf = plm_buffer_create_with_capacity(256 * 1024);
  plm_buffer_set_load_callback(p->vbuf, load_video, p);
  p->video = plm_video_create_with_buffer(p->vbuf, 1);  // finds the sequence header (demuxes up to it)
  if (!plm_video_has_header(p->video)) {
    fzgx::port::log("Sofdec: %s has no MPEG-1 video\n", fname);
    free_stream(p);
    p->stat = MWSFD_PLY_STAT_ERROR;
    return;
  }
  plm_video_set_intra_dc_precision(p->video, intra_dc_precision(p->vhead));
  if (p->total_frames < 0 || p->fps1000 <= 0) {
    p->fps1000 = static_cast<s32>(std::lround(plm_video_get_framerate(p->video) * 1000.0));
  }
  // the first audio packets come before the video in the files of the game; look a little further for others
  while (!p->audio_stream && p->demuxed < kAudioSearchBytes && demux_packet(p)) {
  }
  pump_audio(p);
  if (p->total_frames < 0 && p->ahdr_ok) {  // no tags: the length of the audio
    p->total_frames = static_cast<s32>(static_cast<double>(p->ahdr.total_samples) / p->ahdr.rate * p->fps1000 / 1000.0);
  }
  fzgx::port::audio::trace("Sofdec start %s (%dx%d, DC %d bits, %d frames, %.3f fps, audio %u Hz x%d)\n", fname,
                           plm_video_get_width(p->video), plm_video_get_height(p->video),
                           8 + intra_dc_precision(p->vhead), p->total_frames, p->fps1000 / 1000.0,
                           p->ahdr_ok ? p->ahdr.rate : 0u, p->ahdr_ok ? p->ahdr.channels : 0);
  fzgx::port::log("Sofdec: movie %s started (%dx%d, %d frames at %.2f fps, audio %u Hz x%d)\n", fname,
                  plm_video_get_width(p->video), plm_video_get_height(p->video), p->total_frames, p->fps1000 / 1000.0,
                  p->ahdr_ok ? p->ahdr.rate : 0u, p->ahdr_ok ? p->ahdr.channels : 0);
  p->stat = MWSFD_PLY_STAT_PLAYING;
}

void mwsfd_get_frame(SofdecPlayer* p, MwsfdFrmObj* frm) {
  frm->bufadr = nullptr;
  frm->fps = p->fps1000;
  frm->frame = p->shown < 0 ? 0 : p->shown;
  if (p->stat != MWSFD_PLY_STAT_PLAYING || p->paused) return;
  if (!p->started) {
    p->started = true;
    if (p->ahdr_ok) {
      p->clock = Clock::kAudio;
    } else {
      p->clock = Clock::kRetrace;
      p->base_retrace = VIGetRetraceCount();
    }
  }
  pump_audio(p);
  const double t = movie_time(p, present_ahead());
  const s32 due = static_cast<s32>(std::floor(t * p->fps1000 / 1000.0 + 1e-6));
  if (due > p->shown && !p->video_end) {
    while (p->decoded <= due) {
      plm_frame_t* f = plm_video_decode(p->video);
      if (!f) {
        p->video_end = true;
        break;
      }
      p->frame = f;
      p->decoded++;
    }
    if (p->decoded - 1 > p->shown && p->frame) {
      p->shown = p->decoded - 1;
      frm->bufadr = p->frame;
      frm->frame = p->shown;
    }
  }
  if (p->video_end && (!p->ahdr_ok || p->clock == Clock::kRetrace)) {  // the audio was heard to its end
    fzgx::port::audio::trace("Sofdec end (%d frames)\n", p->decoded);
    fzgx::port::log("Sofdec: movie %s ended (%d frames)\n", p->fname.c_str(), p->decoded);
    p->stat = MWSFD_PLY_STAT_PLAYEND;
    sync_summary(p, "end");
  }
}

s32 mwsfd_total_frames(const SofdecPlayer* p) { return p->total_frames; }

bool mwsfd_frame_size(const SofdecPlayer* p, int* width, int* height) {
  if (!p->video || !plm_video_has_header(p->video)) return false;
  *width = plm_video_get_width(p->video);
  *height = plm_video_get_height(p->video);
  return true;
}

u32 mwsfd_audio_rate(const SofdecPlayer* p) { return p->ahdr_ok ? p->ahdr.rate : 0; }

double mwsfd_heard_time(const SofdecPlayer* p) { return p->started ? heard_time(p) : -1.0; }

void mwsfd_convert_y84c44(const u8* y, int ystride, const u8* cb, const u8* cr, int cstride, int width, int height,
                          u8* ybuf, u8* cbcrbuf) {
  // luma: GX_TF_I8, 8x4 texel tiles of 32 bytes
  const int tw = (width + 7) / 8, th = (height + 3) / 4;
  u8* d = ybuf;
  for (int ty = 0; ty < th; ty++) {
    for (int tx = 0; tx < tw; tx++) {
      for (int row = 0; row < 4; row++) {
        std::memcpy(d, y + static_cast<size_t>(ty * 4 + row) * ystride + tx * 8, 8);
        d += 8;
      }
    }
  }
  // chroma: GX_TF_IA8 at half size, 4x4 texel tiles of 32 bytes, each texel alpha (Cb) then intensity (Cr)
  const int cw = width / 2, ch = height / 2;
  const int ctw = (cw + 3) / 4, cth = (ch + 3) / 4;
  d = cbcrbuf;
  for (int ty = 0; ty < cth; ty++) {
    for (int tx = 0; tx < ctw; tx++) {
      for (int row = 0; row < 4; row++) {
        const size_t at = static_cast<size_t>(ty * 4 + row) * cstride + tx * 4;
        for (int col = 0; col < 4; col++) {
          *d++ = cb[at + col];
          *d++ = cr[at + col];
        }
      }
    }
  }
}

// ---- the library entry points ------------------------------------------------------------------------

extern "C" {

void mwPlyInitSfdFx(MwsfdInitPrm* iprm) {
  if (iprm && iprm->vhz > 1.0f) g_vhz = iprm->vhz;
  if (!g_mixer_added) {
    fzgx::port::audio::add_frame_mixer(&mix_movies);
    g_mixer_added = true;
  }
}

void mwPlyFinishSfdFx(void) {
  while (!g_players.empty()) mwsfd_destroy(g_players.back());
}

s32 mwPlyCalcWorkCprmSfd(MwsfdCrePrm*) {
  return 0x40;  // the native player keeps its own state
}

MWPLY mwPlyCreateSofdec(MwsfdCrePrm*) {
  auto* p = new SofdecPlayer();
  p->vtbl = &kPlayerIf;
  g_players.push_back(p);
  return p;
}

void mwPlyGetCurFrm(MWPLY ply, MwsfdFrmObj* frm) {
  if (!ply || !frm) return;
  mwsfd_get_frame(static_cast<SofdecPlayer*>(ply), frm);
}

void mwPlyRelCurFrm(MWPLY) {}

s32 mwPlyGetTotalFrm(MWPLY ply) { return ply ? mwsfd_total_frames(static_cast<SofdecPlayer*>(ply)) : -1; }

void mwPlyFxCnvFrmY84C44(MWPLY ply, MwsfdFrmObj* frm, u8* ybuf, u8* cbcrbuf) {
  auto* p = static_cast<SofdecPlayer*>(ply);
  if (!p || !frm || !frm->bufadr || !ybuf || !cbcrbuf) return;
  const auto* f = static_cast<const plm_frame_t*>(frm->bufadr);
  mwsfd_convert_y84c44(f->y.data, static_cast<int>(f->y.width), f->cb.data, f->cr.data, static_cast<int>(f->cb.width),
                       static_cast<int>(f->width), static_cast<int>(f->height), ybuf, cbcrbuf);
}

}  // extern "C"
