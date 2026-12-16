// GPU-side data layouts shared by the GX front end and the shaders (std140, every member is an
// array of 16-byte vectors so the C++ and GLSL layouts match trivially). The GLSL declarations in
// src/render/shaders/gx_common.glsl must be kept in sync with these structures.
#pragma once

#include <cstdint>

namespace fzgx::render {

// One vertex as decoded from immediate mode / display lists / vertex arrays.
struct GpuVertex {
  float pos[3];
  float nrm[3];
  float bin[3];
  float tan[3];
  uint8_t col0[4];   // RGBA8
  uint8_t col1[4];
  float tex[8][2];   // s, t
  uint8_t mtx[12];   // [0] position/normal matrix row, [1..8] texture matrix rows, [9] flags (bit0 has color0, bit1 has color1)
};
static_assert(sizeof(GpuVertex) == 132, "GpuVertex layout");

// Transform unit state (vertex shader).
struct alignas(16) VertexUniforms {
  float posmtx[68][4];     // position/texture matrix memory, one row per entry (GX_PNMTX0 = row 0, GX_IDENTITY = row 60)
  float nrmmtx[32][4];     // normal matrix memory as 128 consecutive floats (matrix for row index r starts at float 3*r)
  float postmtx[64][4];    // dual texture transform matrices (GX_PTTEXMTX0 = row 0, GX_PTIDENTITY = row 61)
  float lights[8][5][4];   // per light: color (0..1), cos attenuation a0..a2, distance attenuation k0..k2, position, direction
  float proj[2][4];        // p0..p3 | p4, p5, orthographic (1/0), unused
  float amb[2][4];         // ambient colour register of channel 0/1 (0..1)
  float mat[2][4];         // material colour register of channel 0/1
  uint32_t chan_ctrl[4];   // control of COLOR0, COLOR1, ALPHA0, ALPHA1 (see kChan*)
  uint32_t texgen[8][4];   // x: type | src << 4 | normalize << 9, y: post matrix row, z: tex offset flags (bit0 lines, bit1 points)
  uint32_t counts[4];      // x: number of colour channels, y: number of texgens
  float raster[4];         // line width, point size (EFB pixels), viewport width, height (EFB pixels)
  float tex_offset[4];     // line, point texture coordinate offsets (normalised units)
};
static_assert(sizeof(VertexUniforms) == 222 * 16, "VertexUniforms layout");

// Channel control word.
constexpr uint32_t kChanLighting = 1u << 0;   // lighting enabled
constexpr uint32_t kChanMatVtx = 1u << 1;     // material colour from the vertex (else register)
constexpr uint32_t kChanAmbVtx = 1u << 2;     // ambient colour from the vertex (else register)
constexpr int kChanLightShift = 3;            // 8-bit light mask
constexpr int kChanDiffShift = 11;            // GXDiffuseFn (2 bits)
constexpr int kChanAttnShift = 13;            // 0 none, 1 specular, 2 spot

// Texture environment and pixel engine state (fragment shader).
struct alignas(16) PixelUniforms {
  uint32_t stage[16][4];     // x colour combiner, y alpha combiner, z order/konst/swap, w indirect (see shader)
  int32_t regs[4][4];        // initial TEV registers PREV, REG0..2 (signed 11 bit, RGBA)
  int32_t konst[4][4];       // konst colours (0..255, RGBA)
  uint32_t swap[4][4];       // swap tables: source channel for r, g, b, a
  uint32_t alpha_test[4];    // comp0, ref0, op, comp1
  uint32_t misc[4];          // x: TEV stages, y: indirect stages, z: z-texture op | fmt << 4, w: z-texture bias
  float fog[4];              // A, B, C
  uint32_t fog_info[4];      // x: function (0 off, 2 lin, 4 exp, 5 exp2, 6 revexp, 7 revexp2), y: orthographic, z: range adjust enable, w: range centre (EFB pixels)
  float fog_color[4];        // 0..255
  uint32_t fog_range[3][4];  // 10 range adjustment factors (u16, 256 = 1.0)
  uint32_t ind_order[4][4];  // per indirect stage: texcoord, texmap, scale_s, scale_t (as shift amounts)
  int32_t ind_mtx[3][2][4];  // indirect matrices: two rows of three s1.10 values, w = scale exponent
  uint32_t pe[4];            // x: dst alpha enable, y: dst alpha value, z: EFB has alpha, w: alpha compare ref1
  float texsize[8][4];       // w, h, 1/w, 1/h of every texture map
  float efb[4];              // x: EFB pixels per native pixel
};
static_assert(sizeof(PixelUniforms) == 56 * 16, "PixelUniforms layout");

}  // namespace fzgx::render
