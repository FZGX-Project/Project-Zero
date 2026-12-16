// Native ADXT: stream players for ADX music and AHX voices.
//
// A player reads its file through the DVD API in 64 KB chunks (asynchronous reads, completed at
// safe points), decodes ahead into a PCM FIFO at the file's rate and is mixed into the AX main bus
// as a stream voice every 5 ms AX frame (windowed-sinc resampling to 32 kHz). ADXM_ExecMain (once
// per game frame) does the file and decoding work; the AX frame mixer only pulls PCM and tops the
// FIFO up if it runs low. ADX loop points are followed when the loop flag is set (default).
#include <cmath>
#include <cstring>
#include <vector>

#include "audio/audio_port.h"
#include "cri/cri_adxt.h"
#include "cri_codec.h"
#include "cri_port.h"
#include "dolphin/dvd.h"
#include "dolphin/os.h"
#include "port.h"
#include "stall_marker.h"

namespace cri = fzgx::port::cri;

namespace {

constexpr u32 kChunk = 64 * 1024;       // bytes per DVD read
constexpr size_t kAhead = 128 * 1024;   // compressed bytes kept ahead of the decoder
constexpr size_t kFifoFrames = 32768;   // PCM FIFO capacity (frames at the file's rate)
constexpr size_t kFillFrames = 16384;   // decode ahead up to this many frames
constexpr size_t kReadyFrames = 4096;   // frames needed before playback starts
constexpr int kTaps = 16;               // resampler taps
constexpr int kPhases = 128;
constexpr int kMaxPlayers = 16;

}  // namespace

struct ADXT_OBJ {
  DVDFileInfo fi;  // first member: DVD callbacks get &fi
  bool used = false;
  s32 maxnch = 2;
  s32 stat = ADXT_STAT_STOP;
  bool paused = false;
  bool loop_flag = true;
  bool ahx_attached = false;
  s32 volume = 0;   // 0.1 dB
  f32 gain = 1.0f;  // linear
  u32 gen = 0;      // bumped by every start/stop: stale read completions are ignored
  std::string fname;  // the file of the last ADXT_StartFname, "" after ADXT_Stop (development: stream_file)

  // file reading
  bool file_open = false, read_busy = false, reads_done = false, close_pending = false;
  u32 read_gen = 0;
  u32 read_off = 0, read_limit = 0, loop_byte = 0;
  bool wrap_reads = false;
  std::vector<u8> staging;
  u32 staging_len = 0;
  std::vector<u8> data;  // compressed bytes; data[data_pos..] not yet decoded
  size_t data_pos = 0;

  // decoding
  bool have_header = false, dec_done = false;
  cri::StreamHeader hdr;
  cri::AdxDecoder adx;
  cri::AhxDecoder ahx;
  u32 next_sample = 0;  // index (in the file) of the next decoded sample
  u32 skip = 0;         // samples to drop after a loop jump into the middle of a block

  // PCM FIFO (interleaved stereo float frames, absolute frame counters)
  std::vector<f32> fifo;
  u64 fifo_read = 0, fifo_write = 0;

  // resampler: output position in input frames (32.32 fixed point) and its step
  u64 pos = 0, step = 0;
  f32 kernel[kPhases][kTaps];
};

namespace {

ADXT_OBJ g_players[kMaxPlayers];
bool g_init = false;
bool g_output_mono = false;
ADXT_CbErr g_err_fn = nullptr;
void* g_err_obj = nullptr;

void report_error(ADXT_OBJ* obj, const char* msg) {
  fzgx::port::log("ADXT: %s\n", msg);
  if (g_err_fn) g_err_fn(g_err_obj ? g_err_obj : obj, const_cast<char*>(msg));
  (void)obj;
}

bool valid(ADXT adxt) {
  return adxt && adxt >= g_players && adxt < g_players + kMaxPlayers && adxt->used;
}

void close_file(ADXT_OBJ* o) {
  if (o->read_busy) DVDCancelAsync(&o->fi.cb, nullptr);
  o->read_busy = false;
  if (o->file_open) DVDClose(&o->fi);
  o->file_open = false;
  o->close_pending = false;
}

void reset_stream(ADXT_OBJ* o) {
  o->gen++;
  o->reads_done = o->have_header = o->dec_done = o->wrap_reads = false;
  o->read_off = o->read_limit = o->loop_byte = 0;
  o->data.clear();
  o->data_pos = 0;
  o->next_sample = o->skip = 0;
  o->fifo_read = o->fifo_write = 0;
  o->pos = 0;
  o->ahx.reset();
}

void read_done(s32 result, DVDFileInfo* fi) {
  auto* o = reinterpret_cast<ADXT_OBJ*>(fi);  // fi is the first member
  if (!o->read_busy || o->read_gen != o->gen) return;
  o->read_busy = false;
  if (result <= 0) {
    o->stat = ADXT_STAT_ERROR;
    report_error(o, "file read error");
    return;
  }
  if (o->data_pos > 0 && o->data_pos >= o->data.size() / 2) {  // drop consumed bytes
    o->data.erase(o->data.begin(), o->data.begin() + static_cast<std::ptrdiff_t>(o->data_pos));
    o->data_pos = 0;
  }
  o->data.insert(o->data.end(), o->staging.begin(), o->staging.begin() + o->staging_len);
}

// Issues the next read if the decoder will need more bytes.
void schedule_read(ADXT_OBJ* o) {
  if (!o->file_open || o->read_busy || o->reads_done) return;
  if (o->data.size() - o->data_pos >= kAhead) return;
  if (o->read_off >= o->read_limit) {
    if (!o->wrap_reads) {
      o->reads_done = true;
      return;
    }
    o->read_off = o->loop_byte;  // looping: the byte stream continues at the loop start block
  }
  const u32 len = std::min<u32>(kChunk, o->read_limit - o->read_off);
  o->staging.resize(kChunk);
  o->staging_len = len;
  o->read_busy = true;
  o->read_gen = o->gen;
  const fzgx::stall::Block blocked("music stream read (ADX)");  // the stall catcher's (docs/DIAGNOSTICS.md "Stalls")
  if (!DVDReadAsyncPrio(&o->fi, o->staging.data(), static_cast<s32>(len), static_cast<s32>(o->read_off), read_done, 2)) {
    o->read_busy = false;
    o->stat = ADXT_STAT_ERROR;
    report_error(o, "cannot read the stream file");
    return;
  }
  o->read_off += len;
}

void build_kernel(ADXT_OBJ* o) {
  const f64 ratio = static_cast<f64>(o->hdr.rate) / fzgx::port::audio::kAxRate;
  o->step = static_cast<u64>(ratio * 4294967296.0);
  const f64 fc = (ratio > 1.0 ? 1.0 / ratio : 1.0) * 0.90;  // cut-off relative to the input Nyquist
  for (int p = 0; p < kPhases; p++) {
    const f64 frac = static_cast<f64>(p) / kPhases;
    f64 sum = 0, w[kTaps];
    for (int t = 0; t < kTaps; t++) {
      const f64 x = (t - (kTaps / 2 - 1)) - frac;  // taps at -7 .. +8 around the position
      const f64 a = 3.141592653589793 * fc * x;
      const f64 sinc = std::fabs(a) < 1e-9 ? 1.0 : std::sin(a) / a;
      const f64 r = x / (kTaps / 2.0);
      const f64 win = std::fabs(r) >= 1.0 ? 0.0 : 0.5 + 0.5 * std::cos(3.141592653589793 * r);
      w[t] = sinc * win;
      sum += w[t];
    }
    for (int t = 0; t < kTaps; t++) o->kernel[p][t] = static_cast<f32>(w[t] / sum);
  }
}

bool parse(ADXT_OBJ* o) {
  const size_t avail = o->data.size();
  if (avail < 0x40 && !o->reads_done) return false;
  if (!cri::parse_header(o->data.data(), avail, o->hdr) || o->hdr.data_offset > avail ||
      (o->hdr.codec == cri::Codec::kAhx && !o->ahx_attached) || o->hdr.channels > 2) {
    o->stat = ADXT_STAT_ERROR;
    report_error(o, "unsupported stream header");
    return false;
  }
  o->have_header = true;
  o->data_pos = o->hdr.data_offset;
  o->read_limit = o->fi.length;
  if (o->hdr.codec == cri::Codec::kAdx) {
    o->adx.reset(o->hdr);
    if (o->hdr.loop && o->loop_flag) {
      const u32 group = static_cast<u32>(o->adx.group_bytes());
      const u32 per = cri::AdxDecoder::kSamplesPerBlock;
      o->read_limit = o->hdr.data_offset + (o->hdr.loop_end + per - 1) / per * group;
      o->loop_byte = o->hdr.data_offset + o->hdr.loop_start / per * group;
      o->wrap_reads = true;
      if (o->read_off > o->read_limit) {  // the first chunk already went past the loop end
        o->data.resize(o->read_limit);
        o->read_off = o->read_limit;
      }
    }
  }
  o->fifo.assign(kFifoFrames * 2, 0.0f);
  build_kernel(o);
  o->stat = ADXT_STAT_PREP;
  return true;
}

void push_frames(ADXT_OBJ* o, const int16_t* pcm, u32 count, int channels) {
  for (u32 i = 0; i < count; i++) {
    const size_t at = static_cast<size_t>(o->fifo_write % kFifoFrames) * 2;
    const f32 l = pcm[i * channels], r = channels > 1 ? pcm[i * channels + 1] : l;
    o->fifo[at] = l;
    o->fifo[at + 1] = r;
    o->fifo_write++;
  }
}

// Decodes one block group / frame into the FIFO. Returns false if it needs more data or is done.
bool decode_some(ADXT_OBJ* o) {
  if (o->dec_done) return false;
  const cri::StreamHeader& h = o->hdr;
  const size_t avail = o->data.size() - o->data_pos;
  if (h.codec == cri::Codec::kAdx) {
    const size_t group = o->adx.group_bytes();
    if (avail < group) {
      if (o->reads_done) o->dec_done = true;
      return false;
    }
    int16_t pcm[cri::AdxDecoder::kSamplesPerBlock * 2];
    if (!o->adx.decode_group(o->data.data() + o->data_pos, pcm)) {
      o->dec_done = true;
      return false;
    }
    o->data_pos += group;
    const u32 block_start = o->next_sample;
    const u32 end = (h.loop && o->loop_flag) ? h.loop_end : h.total_samples;
    u32 n = cri::AdxDecoder::kSamplesPerBlock;
    if (block_start + n > end) n = end > block_start ? end - block_start : 0;
    const u32 first = std::min(o->skip, n);
    push_frames(o, pcm + first * h.channels, n - first, h.channels);
    o->skip = 0;
    o->next_sample = block_start + cri::AdxDecoder::kSamplesPerBlock;
    if (o->next_sample >= end) {
      if (h.loop && o->loop_flag) {  // the next block in the byte stream is the loop start block
        o->next_sample = h.loop_start / cri::AdxDecoder::kSamplesPerBlock * cri::AdxDecoder::kSamplesPerBlock;
        o->skip = h.loop_start - o->next_sample;
      } else {
        o->dec_done = true;
      }
    }
    return true;
  }
  // AHX
  if (avail < 2048 && !o->reads_done) return false;  // wait for a whole frame
  const u8* p = o->data.data() + o->data_pos;
  const size_t sync = cri::AhxDecoder::find_sync(p, avail);
  size_t used = 0;
  int16_t pcm[cri::AhxDecoder::kSamplesPerFrame];
  if (sync >= avail || !o->ahx.decode_frame(p + sync, avail - sync, used, pcm)) {
    if (o->reads_done) o->dec_done = true;
    return false;
  }
  o->data_pos += sync + used;
  u32 n = cri::AhxDecoder::kSamplesPerFrame;
  if (o->next_sample + n > h.total_samples) n = h.total_samples > o->next_sample ? h.total_samples - o->next_sample : 0;
  push_frames(o, pcm, n, 1);
  o->next_sample += cri::AhxDecoder::kSamplesPerFrame;
  if (o->next_sample >= h.total_samples) o->dec_done = true;
  return true;
}

u64 fifo_frames(const ADXT_OBJ* o) { return o->fifo_write - o->fifo_read; }

// File and decoding work (game side).
void pump(ADXT_OBJ* o) {
  if (o->close_pending) close_file(o);
  if (o->stat == ADXT_STAT_STOP || o->stat == ADXT_STAT_ERROR || o->stat == ADXT_STAT_PLAYEND) return;
  schedule_read(o);
  if (!o->have_header) {
    if (!parse(o)) return;
    schedule_read(o);
  }
  while (fifo_frames(o) < kFillFrames && decode_some(o)) schedule_read(o);
  if (o->stat == ADXT_STAT_PREP && (fifo_frames(o) >= kReadyFrames || o->dec_done)) o->stat = ADXT_STAT_PLAYING;
  if (o->stat == ADXT_STAT_PLAYING && o->dec_done) o->stat = ADXT_STAT_DECEND;
}

f32 fifo_at(const ADXT_OBJ* o, s64 frame, int ch) {
  if (frame < static_cast<s64>(o->fifo_read) || frame >= static_cast<s64>(o->fifo_write)) return 0.0f;
  return o->fifo[static_cast<size_t>(frame % static_cast<s64>(kFifoFrames)) * 2 + ch];
}

// AX frame mixer: adds every playing stream to the main bus.
void mix_streams(int32_t* l, int32_t* r, int n) {
  for (ADXT_OBJ& obj : g_players) {
    ADXT_OBJ* o = &obj;
    if (!o->used || o->paused || (o->stat != ADXT_STAT_PLAYING && o->stat != ADXT_STAT_DECEND)) continue;
    // make sure the FIFO covers this frame (decoding is cheap; reads stay on the game side)
    const u64 need = ((o->pos + o->step * static_cast<u64>(n)) >> 32) + kTaps;
    while (o->fifo_write < need && decode_some(o)) {
    }
    for (int i = 0; i < n; i++) {
      const s64 ip = static_cast<s64>(o->pos >> 32);
      if (o->dec_done && ip >= static_cast<s64>(o->fifo_write)) {
        o->stat = ADXT_STAT_PLAYEND;
        o->close_pending = true;
        break;
      }
      if (ip + kTaps / 2 >= static_cast<s64>(o->fifo_write) && !o->dec_done) break;  // underrun
      const f32* k = o->kernel[(o->pos >> 25) & (kPhases - 1)];
      f32 al = 0.0f, ar = 0.0f;
      for (int t = 0; t < kTaps; t++) {
        const s64 f = ip + t - (kTaps / 2 - 1);
        al += k[t] * fifo_at(o, f, 0);
        ar += k[t] * fifo_at(o, f, 1);
      }
      if (g_output_mono) al = ar = 0.5f * (al + ar);
      l[i] += static_cast<int32_t>(al * o->gain);
      r[i] += static_cast<int32_t>(ar * o->gain);
      o->pos += o->step;
    }
    // frames older than the resampler window are no longer needed
    const s64 keep = static_cast<s64>(o->pos >> 32) - kTaps;
    if (keep > static_cast<s64>(o->fifo_read)) o->fifo_read = static_cast<u64>(std::min<s64>(keep, static_cast<s64>(o->fifo_write)));
  }
}

}  // namespace

namespace fzgx::port::cri {

int movie_player_count();  // mwsfd.cpp

Usage usage() {
  Usage u;
  for (const ADXT_OBJ& o : g_players) {
    if (!o.used) continue;
    u.adx_players++;
    if (o.file_open) u.adx_open++;
    if (o.stat != ADXT_STAT_STOP) u.adx_playing++;
    u.adx_buffered += o.data.capacity() + o.staging.capacity() + o.fifo.capacity() * sizeof(f32);
  }
  u.movie_players = movie_player_count();
  return u;
}

std::string stream_file(const void* player) {
  for (const ADXT_OBJ& o : g_players)
    if (&o == player) return o.used ? o.fname : std::string();
  return std::string();
}

}  // namespace fzgx::port::cri

extern "C" {

void ADXT_Init(void) {
  if (g_init) return;
  g_init = true;
  for (ADXT_OBJ& o : g_players) o.used = false;
  fzgx::port::audio::add_frame_mixer(&mix_streams);
}

void ADXT_Finish(void) {
  ADXT_DestroyAll();
  g_init = false;
}

ADXT ADXT_Create(s32 maxnch, void* work, s32 worksize) {
  (void)work;
  (void)worksize;
  if (maxnch < 1 || maxnch > ADXT_MAX_NCH) {
    report_error(nullptr, "E02080804 ADXT_Create: parameter error");
    return nullptr;
  }
  for (ADXT_OBJ& o : g_players) {
    if (o.used) continue;
    reset_stream(&o);
    o.used = true;
    o.maxnch = maxnch;
    o.stat = ADXT_STAT_STOP;
    o.paused = false;
    o.loop_flag = true;
    o.ahx_attached = false;
    o.volume = 0;
    o.gain = 1.0f;
    return &o;
  }
  report_error(nullptr, "ADXT_Create: no free player");
  return nullptr;
}

void ADXT_Destroy(ADXT adxt) {
  if (!valid(adxt)) return;
  ADXT_Stop(adxt);
  adxt->used = false;  // the object stays allocated: late DVD events may still look at it
}

void ADXT_DestroyAll(void) {
  for (ADXT_OBJ& o : g_players)
    if (o.used) ADXT_Destroy(&o);
}

void ADXT_StartFname(ADXT adxt, const char* fname) {
  if (!valid(adxt) || !fname) {
    report_error(adxt, "E02080807 ADXT_StartFname: parameter error");
    return;
  }
  ADXT_Stop(adxt);
  reset_stream(adxt);
  if (!DVDOpen(fname, &adxt->fi)) {
    adxt->stat = ADXT_STAT_ERROR;
    report_error(adxt, "ADXT_StartFname: cannot open the file");
    return;
  }
  fzgx::port::audio::trace("ADXT %d start %s (vol %d)\n", static_cast<int>(adxt - g_players), fname, adxt->volume);
  adxt->fname = fname;
  adxt->file_open = true;
  adxt->read_limit = adxt->fi.length;
  adxt->stat = ADXT_STAT_DECINFO;
  pump(adxt);
}

void ADXT_Stop(ADXT adxt) {
  if (!valid(adxt)) return;
  if (adxt->stat != ADXT_STAT_STOP) fzgx::port::audio::trace("ADXT %d stop\n", static_cast<int>(adxt - g_players));
  close_file(adxt);
  reset_stream(adxt);
  adxt->stat = ADXT_STAT_STOP;
  adxt->fname.clear();
}

s32 ADXT_GetStat(ADXT adxt) {
  if (!valid(adxt)) return ADXT_STAT_ERROR;
  return adxt->stat;
}

void ADXT_Pause(ADXT adxt, s32 sw) {
  if (valid(adxt) && adxt->paused != (sw != 0))
    fzgx::port::audio::trace("ADXT %d %s\n", static_cast<int>(adxt - g_players), sw ? "pause" : "resume");
  if (valid(adxt)) adxt->paused = sw != 0;
}

s32 ADXT_GetStatPause(ADXT adxt) { return valid(adxt) && adxt->paused ? 1 : 0; }

void ADXT_SetOutVol(ADXT adxt, s32 vol) {
  if (!valid(adxt)) return;
  if (vol != adxt->volume) fzgx::port::audio::trace("ADXT %d volume %d\n", static_cast<int>(adxt - g_players), vol);
  adxt->volume = vol;
  adxt->gain = vol <= ADXT_OUTVOL_MIN ? 0.0f : static_cast<f32>(std::pow(10.0, vol / 200.0f));
}

s32 ADXT_GetOutVol(ADXT adxt) { return valid(adxt) ? adxt->volume : 0; }

s32 ADXT_IsReadyPlayStart(ADXT adxt) {
  if (!valid(adxt)) return 0;
  return adxt->stat == ADXT_STAT_PLAYING || adxt->stat == ADXT_STAT_DECEND || adxt->stat == ADXT_STAT_PLAYEND ? 1 : 0;
}

void ADXT_SetLpFlg(ADXT adxt, s32 flg) {
  if (valid(adxt)) adxt->loop_flag = flg != 0;
}

s32 ADXT_GetNumSmplObuf(ADXT adxt, s32) { return valid(adxt) ? static_cast<s32>(fifo_frames(adxt)) : 0; }
s32 ADXT_GetSfreq(ADXT adxt) { return valid(adxt) && adxt->have_header ? static_cast<s32>(adxt->hdr.rate) : 0; }
s32 ADXT_GetNumChan(ADXT adxt) { return valid(adxt) && adxt->have_header ? adxt->hdr.channels : 0; }
s32 ADXT_GetDecNumSmpl(ADXT adxt) { return valid(adxt) ? static_cast<s32>(adxt->next_sample) : 0; }

void ADXT_EntryErrFunc(ADXT_CbErr fn, void* obj) {
  g_err_fn = fn;
  g_err_obj = obj;
}

void ADXT_SetOutputMono(s32 flag) { g_output_mono = flag != 0; }

void ADXT_AttachAHX(ADXT adxt, void*, s32) {
  if (valid(adxt)) adxt->ahx_attached = true;
}

void ADXT_DetachAHX(ADXT adxt) {
  if (valid(adxt)) adxt->ahx_attached = false;
}

void ADXM_SetupThrd(ADXM_TPRM*) {}
void ADXM_ShutdownThrd(void) {}

s32 ADXM_ExecMain(void) {
  for (ADXT_OBJ& o : g_players)
    if (o.used) pump(&o);
  return 0;
}

void ADXGC_SetupFileSystem(void*) { OSReport("ADXGCSDK native\n"); }

}  // extern "C"
