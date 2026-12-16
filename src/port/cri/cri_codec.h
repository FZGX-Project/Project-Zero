// CRI codecs used by the native ADXT player, the tests and the sndplay tool: ADX (4-bit ADPCM with
// a fixed second-order predictor) and AHX (CRI's voice format: MPEG-2 Layer II mono frames).
// Format knowledge only (header fields, block layout); the decoders are our own.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fzgx::port::cri {

// ---- container header ("\x80\x00" + offset; data starts at offset + 4) --------------------------

enum class Codec { kAdx, kAhx };

struct StreamHeader {
  Codec codec = Codec::kAdx;
  int encoding = 0;      // 3 = ADX (fixed predictor), 0x10/0x11 = AHX
  int block_size = 0;    // ADX: bytes per channel block (18)
  int bits = 0;          // ADX: bits per sample (4)
  int channels = 0;
  uint32_t rate = 0;     // Hz
  uint32_t total_samples = 0;
  uint32_t data_offset = 0;  // first byte of audio data
  uint16_t highpass = 0;     // ADX predictor cut-off, Hz
  int version = 0;
  int flags = 0;             // ADX: 8/9 = encrypted (not supported)
  bool loop = false;         // ADX: loop points present and enabled
  uint32_t loop_start = 0;   // samples
  uint32_t loop_end = 0;     // samples (exclusive)
};

// Parses the header in `p` (at least the first 0x40 bytes, or the whole header). Returns false if
// it is not a supported ADX/AHX stream.
bool parse_header(const uint8_t* p, size_t n, StreamHeader& h);

// ---- ADX --------------------------------------------------------------------------------------

class AdxDecoder {
 public:
  void reset(const StreamHeader& h);
  // Bytes of one block group (all channels).
  size_t group_bytes() const { return static_cast<size_t>(block_) * channels_; }
  // Decodes one block group (`group_bytes()` bytes) into 32 interleaved frames (`channels` samples
  // each). Returns false at the end-of-stream marker.
  bool decode_group(const uint8_t* p, int16_t* out);
  static constexpr int kSamplesPerBlock = 32;

 private:
  int channels_ = 0, block_ = 18;
  int32_t coef1_ = 0, coef2_ = 0;  // 4.12 fixed point
  int32_t hist1_[8] = {}, hist2_[8] = {};
};

// ---- AHX (MPEG-2 Layer II, mono) -------------------------------------------------------------

class AhxDecoder {
 public:
  AhxDecoder();
  void reset();
  // Decodes the frame that starts at `p` (sync word first). `consumed` receives the frame length
  // (to the next byte boundary after its last used bit). Returns false if `p` is not a decodable
  // frame header (end of stream, "AHXE" footer, corrupt data).
  bool decode_frame(const uint8_t* p, size_t n, size_t& consumed, int16_t out[1152]);
  // Offset of the next frame header at or after `p` within `n` bytes, or n if none.
  static size_t find_sync(const uint8_t* p, size_t n);
  static constexpr int kSamplesPerFrame = 1152;

  // Polyphase synthesis of one time slot: 32 subband samples in, 32 PCM samples (float, 1.0 = full
  // scale) out. Exposed for the tests.
  void synthesize(const float subbands[32], float pcm[32]);
  // The matching analysis (32 new PCM samples in, 32 subband samples out); tests only.
  void analyze(const float pcm[32], float subbands[32]);

 private:
  float hist_[16][32];      // subband vectors of the last 16 time slots (synthesis)
  int hist_pos_ = 0;
  float ahist_[512];        // input history (analysis)
};

// Whole-file helper for tools/tests: decodes an ADX/AHX file image to interleaved PCM (loops are
// not followed). Returns false on unsupported data.
bool decode_file(const std::vector<uint8_t>& file, StreamHeader& h, std::vector<int16_t>& pcm);

}  // namespace fzgx::port::cri
