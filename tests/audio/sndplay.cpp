// sndplay: decodes the game's sound files with the platform-layer decoders and writes WAV files
// (development tool; reads the user's extracted data, writes outside the repository).
//
//   sndplay [-o OUTDIR] [-q] FILE_OR_DIR...
//
// .adx (music) and .ahx (voices) files are decoded with src/port/cri; a statistics line per file
// (rate, channels, samples, RMS level, high-frequency ratio, AHX frame resync gaps) helps to spot
// decoding errors without listening. sasnd sound-effect banks ("gcaxDTPK", normal_se/PACK*.bin)
// are split into one WAV per wave (DSP-ADPCM / PCM, loop points in a "smpl" chunk); each ADPCM
// wave's predictor/scale (and loop predictor/scale) is checked against its frame headers.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "audio/dsp_adpcm.h"
#include "cri/cri_codec.h"
#include "gcax_bank.h"

namespace fs = std::filesystem;
using fzgx::port::cri::StreamHeader;

namespace {

bool read_file(const fs::path& p, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), {});
  return true;
}

void put32(std::ofstream& f, uint32_t v) {
  const char b[4] = {static_cast<char>(v), static_cast<char>(v >> 8), static_cast<char>(v >> 16), static_cast<char>(v >> 24)};
  f.write(b, 4);
}
void put16(std::ofstream& f, uint16_t v) {
  const char b[2] = {static_cast<char>(v), static_cast<char>(v >> 8)};
  f.write(b, 2);
}

// loop_end < 0: no loop. Looping sounds get a "smpl" chunk (end sample inclusive).
bool write_wav(const fs::path& p, const std::vector<int16_t>& pcm, int channels, uint32_t rate, int64_t loop_start = 0,
               int64_t loop_end = -1) {
  std::ofstream f(p, std::ios::binary);
  if (!f) return false;
  const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2);
  const uint32_t smpl = loop_end >= 0 ? 8 + 60 : 0;
  f.write("RIFF", 4);
  put32(f, 36 + bytes + smpl);
  f.write("WAVEfmt ", 8);
  put32(f, 16);
  put16(f, 1);
  put16(f, static_cast<uint16_t>(channels));
  put32(f, rate);
  put32(f, rate * channels * 2);
  put16(f, static_cast<uint16_t>(channels * 2));
  put16(f, 16);
  f.write("data", 4);
  put32(f, bytes);
  for (int16_t s : pcm) put16(f, static_cast<uint16_t>(s));
  if (loop_end >= 0) {
    f.write("smpl", 4);
    put32(f, 60);
    const uint32_t fields[15] = {0, 0, 1000000000u / rate, 60, 0, 0, 0, 1, 0,  // header, one loop
                                 0, 0, static_cast<uint32_t>(loop_start), static_cast<uint32_t>(loop_end), 0, 0};
    for (uint32_t v : fields) put32(f, v);
  }
  return static_cast<bool>(f);
}

void stats(const std::vector<int16_t>& pcm, int channels, double& rms, double& hf) {
  double sum = 0, dsum = 0;
  for (size_t i = 0; i < pcm.size(); i++) {
    sum += static_cast<double>(pcm[i]) * pcm[i];
    if (i >= static_cast<size_t>(channels)) {
      const double d = static_cast<double>(pcm[i]) - pcm[i - channels];
      dsum += d * d;
    }
  }
  rms = pcm.empty() ? 0 : std::sqrt(sum / pcm.size());
  hf = sum > 0 ? std::sqrt(dsum / sum) : 0;
}

// AHX frame walk: how far the next sync word is from the end of each decoded frame.
void ahx_gaps(const std::vector<uint8_t>& file, const StreamHeader& h, int& frames, int& max_gap, int& bad) {
  fzgx::port::cri::AhxDecoder dec;
  int16_t buf[1152];
  size_t pos = h.data_offset;
  frames = max_gap = bad = 0;
  while (pos < file.size()) {
    size_t used = 0;
    if (!dec.decode_frame(file.data() + pos, file.size() - pos, used, buf)) break;
    frames++;
    pos += used;
    const size_t window = std::min<size_t>(file.size() - pos, 4096);
    const size_t gap = fzgx::port::cri::AhxDecoder::find_sync(file.data() + pos, window);
    if (gap == window) break;
    if (static_cast<int>(gap) > max_gap) max_gap = static_cast<int>(gap);
    if (gap > 2) bad++;
    pos += gap;
  }
}

// Decodes one bank wave once from the start, the way an AX voice plays it (no loop repeats).
bool decode_wave(const gcax::Bank& b, const gcax::Wave& w, std::vector<int16_t>& pcm) {
  const uint32_t n = gcax::sample_count(w);
  size_t need = 0;
  switch (w.format()) {
    case gcax::Format::kPcm16: need = size_t(n) * 2; break;
    case gcax::Format::kPcm8: need = n; break;
    case gcax::Format::kAdpcm: need = (size_t(n) + 13) / 14 * 8; break;
  }
  if (size_t(w.offset) + need > b.pcmd_size) return false;
  pcm.assign(n, 0);
  const uint8_t* src = b.pcmd + w.offset;
  if (w.format() == gcax::Format::kPcm16) {
    for (uint32_t i = 0; i < n; i++) pcm[i] = static_cast<int16_t>(gcax::be16(src + 2 * i));
  } else if (w.format() == gcax::Format::kPcm8) {
    for (uint32_t i = 0; i < n; i++) pcm[i] = static_cast<int16_t>(static_cast<int8_t>(src[i]) * 256);
  } else {
    fzgx::port::audio::dsp_adpcm_decode(src, n, w.coefs, pcm.data(), static_cast<int16_t>(w.yn1),
                                         static_cast<int16_t>(w.yn2));
  }
  return true;
}

bool process_bank(const fs::path& in, const std::vector<uint8_t>& file, const fs::path& outdir, bool quiet) {
  gcax::Bank b;
  if (!gcax::parse(file.data(), file.size(), b)) {
    std::fprintf(stderr, "%s: bad gcax bank\n", in.string().c_str());
    return false;
  }
  std::printf("%s: sasnd bank id 0x%08X, %u tones, %zu waves, PCMD %u bytes\n", in.filename().string().c_str(),
              b.bank_id, b.tone_count, b.waves.size(), b.pcmd_size);
  int bad = 0, loops = 0, shifted_loops = 0, adpcm = 0, pcm16 = 0, pcm8 = 0;
  double seconds = 0;
  for (size_t i = 0; i < b.waves.size(); i++) {
    const gcax::Wave& w = b.waves[i];
    std::vector<int16_t> pcm;
    const bool ok = decode_wave(b, w, pcm);
    const uint32_t ls = gcax::sample_of(w, w.loop_start), le = gcax::sample_count(w) - 1;
    // The first frame header must match pred_scale. Loop history: the bank tool stored the two
    // samples before (loop start - 1) for most loops ("shifted": the loop address points one sample
    // after the sample the history and loop pred_scale were taken for); a few have the exact
    // history. The console uses the stored values after every loop, and so does our AX.
    bool hdr_ok = true, shifted = false;
    if (ok && w.format() == gcax::Format::kAdpcm) {
      hdr_ok = b.pcmd[w.offset] == (w.ps & 0xFF);
      if (w.loop() && ls >= 3) {
        const int16_t l1 = static_cast<int16_t>(w.lyn1), l2 = static_cast<int16_t>(w.lyn2);
        const bool exact = pcm[ls - 1] == l1 && pcm[ls - 2] == l2;
        shifted = !exact && pcm[ls - 2] == l1 && pcm[ls - 3] == l2;
        hdr_ok = hdr_ok && (exact || shifted);
      }
    }
    (w.format() == gcax::Format::kAdpcm ? adpcm : w.format() == gcax::Format::kPcm16 ? pcm16 : pcm8)++;
    if (w.loop()) loops++;
    if (shifted) shifted_loops++;
    if (!ok || !hdr_ok) bad++;
    double rms = 0, hf = 0;
    if (ok) stats(pcm, 1, rms, hf);
    seconds += w.rate ? static_cast<double>(pcm.size()) / w.rate : 0;
    if (!quiet || !ok || !hdr_ok) {
      std::printf("  w%03zu (id 0x%03zX) %s %5u Hz %7zu samples rms %5.0f hf %.3f", i, 0x100 + i,
                  w.format() == gcax::Format::kAdpcm   ? "ADPCM"
                  : w.format() == gcax::Format::kPcm16 ? "PCM16"
                                                       : "PCM8 ",
                  w.rate, pcm.size(), rms, hf);
      if (w.loop()) std::printf(" loop %u..%u%s", ls, le, shifted ? " (history of loop start - 1)" : "");
      if (w.curve) std::printf(" curve");
      std::printf("%s\n", !ok ? " OUT OF RANGE" : !hdr_ok ? " HEADER MISMATCH" : "");
    }
    if (ok && !outdir.empty()) {
      fs::create_directories(outdir);
      char name[64];
      std::snprintf(name, sizeof name, "%s_w%03zu.wav", in.stem().string().c_str(), i);
      if (!write_wav(outdir / name, pcm, 1, w.rate ? w.rate : 32000, ls, w.loop() ? int64_t(le) : -1)) return false;
    }
  }
  std::printf("  %d ADPCM, %d PCM16, %d PCM8, %d looping (%d with shifted loop history), %.1f s, %d bad\n", adpcm,
              pcm16, pcm8, loops, shifted_loops, seconds, bad);
  return bad == 0;
}

bool process(const fs::path& in, const fs::path& outdir, bool quiet) {
  std::vector<uint8_t> file;
  if (!read_file(in, file)) {
    std::fprintf(stderr, "%s: cannot read\n", in.string().c_str());
    return false;
  }
  if (gcax::is_bank(file.data(), file.size())) return process_bank(in, file, outdir, quiet);
  StreamHeader h;
  std::vector<int16_t> pcm;
  if (!fzgx::port::cri::decode_file(file, h, pcm)) {
    std::fprintf(stderr, "%s: not a supported ADX/AHX stream or sasnd bank\n", in.string().c_str());
    return false;
  }
  double rms = 0, hf = 0;
  stats(pcm, h.channels, rms, hf);
  int frames = 0, max_gap = 0, bad = 0;
  if (h.codec == fzgx::port::cri::Codec::kAhx) ahx_gaps(file, h, frames, max_gap, bad);
  const size_t got = pcm.size() / h.channels;
  if (!quiet || got < h.total_samples)
    std::printf("%s: %s %u Hz %dch %zu/%u samples rms %.0f hf %.3f%s", in.filename().string().c_str(),
                h.codec == fzgx::port::cri::Codec::kAdx ? "ADX" : "AHX", h.rate, h.channels, got, h.total_samples, rms,
                hf, h.loop ? " loop" : "");
  if (h.codec == fzgx::port::cri::Codec::kAhx && (!quiet || bad))
    std::printf(" frames %d maxgap %d badgaps %d", frames, max_gap, bad);
  if (!quiet || got < h.total_samples) std::printf("\n");
  if (!outdir.empty()) {
    fs::create_directories(outdir);
    if (!write_wav(outdir / (in.stem().string() + ".wav"), pcm, h.channels, h.rate)) return false;
  }
  return got >= h.total_samples;
}

}  // namespace

int main(int argc, char** argv) {
  fs::path outdir;
  bool quiet = false;
  std::vector<fs::path> inputs;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "-o") && i + 1 < argc)
      outdir = argv[++i];
    else if (!std::strcmp(argv[i], "-q"))
      quiet = true;
    else
      inputs.emplace_back(argv[i]);
  }
  if (inputs.empty()) {
    std::fprintf(stderr, "usage: sndplay [-o OUTDIR] [-q] FILE_OR_DIR...\n");
    return 2;
  }
  int ok = 0, failed = 0;
  for (const fs::path& in : inputs) {
    std::vector<fs::path> files;
    if (fs::is_directory(in)) {
      for (const auto& e : fs::directory_iterator(in)) {
        std::string ext = e.path().extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".adx" || ext == ".ahx" || ext == ".bin") files.push_back(e.path());
      }
    } else {
      files.push_back(in);
    }
    for (const fs::path& f : files) (process(f, outdir, quiet) ? ok : failed)++;
  }
  std::printf("%d decoded, %d failed\n", ok, failed);
  return failed ? 1 : 0;
}
