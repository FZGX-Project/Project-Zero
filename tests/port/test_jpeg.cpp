// JPEG decoder (include/jpeg/jpeg.h): a hand-made 16x16 4:2:0 image, then (with FZGX_DATA=<extracted folder>)
// every frame of the countdown video jpeg/compo.arc.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "jpeg/jpeg.h"

static int failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
      failures++;                                                                   \
    }                                                                               \
  } while (0)

// 16x16, Y 2x2 / Cb 1x1 / Cr 1x1, all quantizers 8, a DC table {00: 0, 01: 5, 10: 7} and an AC table
// {0: EOB}. The MCU: Y DC +72 (Y = 200 everywhere), Cb 0 (128), Cr +20 (148).
static std::vector<u8> make_test_jpeg() {
  std::vector<u8> j = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x12, 0x34, 0xFF, 0xDB, 0x00, 0x43, 0x00};
  for (int i = 0; i < 64; i++) j.push_back(8);
  const u8 sof[] = {0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10, 0x03,
                    0x01, 0x22, 0x00, 0x02, 0x11, 0x00, 0x03, 0x11, 0x00};
  j.insert(j.end(), std::begin(sof), std::end(sof));
  const u8 dht_dc[] = {0xFF, 0xC4, 0x00, 0x16, 0x00, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x05, 0x07};
  j.insert(j.end(), std::begin(dht_dc), std::end(dht_dc));
  const u8 dht_ac[] = {0xFF, 0xC4, 0x00, 0x14, 0x10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00};
  j.insert(j.end(), std::begin(dht_ac), std::end(dht_ac));
  const u8 sos[] = {0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x00, 0x3F, 0x00};
  j.insert(j.end(), std::begin(sos), std::end(sos));
  // Y0: 10 1001000 0 | Y1..Y3: 00 0 | Cb: 00 0 | Cr: 01 10100 0 | padding 11
  const u8 scan[] = {0xA4, 0x00, 0x01, 0xA3, 0xFF, 0xD9};
  j.insert(j.end(), std::begin(scan), std::end(scan));
  return j;
}

// Pixel (x, y) of a GX_TF_RGBA8 texture `width` pixels wide.
static void texel(const std::vector<u8>& tex, int width, int x, int y, u8 rgba[4]) {
  const size_t tile = (static_cast<size_t>(y / 4) * ((width + 3) / 4) + x / 4) * 64;
  const size_t idx = ((y & 3) * 4 + (x & 3)) * 2;
  rgba[3] = tex[tile + idx];
  rgba[0] = tex[tile + idx + 1];
  rgba[1] = tex[tile + 32 + idx];
  rgba[2] = tex[tile + 32 + idx + 1];
}

static void test_synthetic() {
  const std::vector<u8> jpeg = make_test_jpeg();
  JPEGInfo info;
  CHECK(JPEGGetInfo(jpeg.data(), &info));
  CHECK(info.width == 16 && info.height == 16 && info.kind == JPEG_KIND_420);

  std::vector<u8> work(JPEG_WORK_SIZE);
  JPEGDecoder dec;
  u8 error = 0xFF;
  CHECK(JPEGDecoderInit(&dec, &error, work.data(), jpeg.data(), &info));
  CHECK(error == JPEG_ERROR_NONE);
  std::vector<u8> tex(16 * 16 * 4, 0);
  JPEGDecodeRGBA8(&dec, tex.data(), 0x80);
  int bad = 0;
  for (int y = 0; y < 16; y++) {
    for (int x = 0; x < 16; x++) {
      u8 c[4];
      texel(tex, 16, x, y, c);
      // R = 200 + 1.4026 * 20, G = 200 - 0.71414 * 20, B = 200, truncated like psq_st
      if (c[0] != 228 || c[1] != 185 || c[2] != 200 || c[3] != 0x80) bad++;
    }
  }
  CHECK(bad == 0);

  // No work memory, sizes the decoder refuses, a file that is not a JPEG.
  CHECK(!JPEGDecoderInit(&dec, &error, nullptr, jpeg.data(), &info) && error == JPEG_ERROR_NO_WORK);
  JPEGInfo odd = info;
  odd.width = 24;
  CHECK(!JPEGDecoderInit(&dec, &error, work.data(), jpeg.data(), &odd) && error == JPEG_ERROR_BAD_SIZE);
  const u8 not_jpeg[] = {0x12, 0x34, 0x56, 0x78};
  CHECK(!JPEGGetInfo(not_jpeg, &info));
}

static void test_disc_frames(const char* data) {
  std::ifstream f(std::string(data) + "/files/jpeg/compo.arc", std::ios::binary);
  if (!f) {
    std::printf("no jpeg/compo.arc in FZGX_DATA: disc frames skipped\n");
    return;
  }
  const std::vector<u8> arc((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  std::vector<u8> work(JPEG_WORK_SIZE), tex(128 * 128 * 4);
  int frames = 0;
  long brightest = 0;
  for (size_t i = 0; i + 4 < arc.size(); i++) {
    if (arc[i] != 0xFF || arc[i + 1] != 0xD8 || arc[i + 2] != 0xFF || arc[i + 3] != 0xE0) continue;
    JPEGInfo info;
    JPEGDecoder dec;
    u8 error = 0xFF;
    CHECK(JPEGGetInfo(&arc[i], &info));
    CHECK(info.width == 128 && info.height == 128 && info.kind == JPEG_KIND_420);
    CHECK(JPEGDecoderInit(&dec, &error, work.data(), &arc[i], &info) && error == JPEG_ERROR_NONE);
    std::fill(tex.begin(), tex.end(), 0);
    JPEGDecodeRGBA8(&dec, tex.data(), 0xFF);
    // Every texel opaque, no frame saturated; the video fades in from black, then shows the countdown.
    long sum = 0;
    int opaque = 0;
    for (int y = 0; y < 128; y++) {
      for (int x = 0; x < 128; x++) {
        u8 c[4];
        texel(tex, 128, x, y, c);
        opaque += c[3] == 0xFF;
        sum += c[0] + c[1] + c[2];
      }
    }
    CHECK(opaque == 128 * 128);
    const long mean = sum / (128 * 128 * 3);
    CHECK(mean < 250);
    brightest = std::max(brightest, mean);
    frames++;
  }
  std::printf("%d disc frames decoded\n", frames);
  CHECK(frames == 210);
  CHECK(brightest > 100);
}

int main() {
  test_synthetic();
  const char* data = std::getenv("FZGX_DATA");
  if (data) test_disc_frames(data);
  if (failures) {
    std::fprintf(stderr, "%d failures\n", failures);
    return 1;
  }
  std::printf("jpeg: ok\n");
  return 0;
}
