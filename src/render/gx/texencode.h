// GameCube texture formats: encoding RGBA8 pixels into the tiled big-endian GX texel formats an EFB copy writes, the
// reverse of texdecode.h's decode. Used when an EFB copy is read back into game memory (gx.h GXPortCopyToMemory,
// docs/RENDERER.md "Copies read by the CPU"). Pure functions without renderer state (unit tested in
// tests/render/test_texencode.cpp).
#pragma once

#include <cstdint>

namespace fzgx::render::tex {

// True for the formats encode() writes: the formats a GXCopyTex can have (gx.h GXTexFmt / GX_CTF_* codes) - I4, I8,
// IA4, IA8, RGB565, RGB5A3, RGBA8, the colour channel formats R4, RA4, RA8, A8, R8, G8, B8, RG8, GB8, YUVA8 and the
// depth formats Z4, Z8, Z8M, Z8L, Z16, Z16L, Z24X8. Not the compressed (CMPR) or palette (C4, C8, C14X2) formats.
bool can_encode(uint32_t fmt);

// Encodes a width x height picture (`rgba`: 4 bytes a pixel, rows top-down) into `dst`, level_bytes(fmt, width,
// height) bytes in the format's tiles. The input is what tex::decode would give for the texels: the picture an EFB
// copy's GPU texture holds (src/render/shaders/copy.frag writes the copy in that form), so decoding the bytes
// gives the same picture back wherever it was already in the format's precision. Per format family:
//  - one-channel formats (I4, I8, R*, G8, B8, A8, Z4, Z8*): the R byte (copy.frag writes the value into every channel);
//  - two-channel formats (IA4, IA8, RA*, RG8, GB8, Z16*): R as the intensity, A as the alpha (the first byte);
//  - RGB565, RGBA8 (also YUVA8, Z24X8): the channels;
//  - RGB5A3: opaque (1-RRRRR-GGGGG-BBBBB) when the alpha is 0xE0 or more, else 0-AAA-RRRR-GGGG-BBBB - the rule of the
//    console's copy encoder (an alpha that fits in 3 bits is below 0xE0), applied to this function's input. A real
//    RGB5A3 copy reaches it through copy.frag's GPU-side texture, which follows the same rule since 0.8.1 (opaque with
//    5-bit colour from alpha 0xE0 on, else 4-bit colour and the alpha rounded to 3 bits), so such a copy read back
//    gives the texels copy.frag's texture holds. The game reads back only I8 copies (game.c, the race captures); its
//    RGB5A3 copies (face.c, the pilots' faces; screen_effect.c, the screen effects' images) stay on the GPU. A
//    translucent input texel whose 3-bit alpha is 7 (not one copy.frag writes) decodes to alpha 255 and so comes back
//    opaque.
// Each channel is rounded to the format's nearest level (n = round(v * levels / 255)). Texels of partial tiles beyond
// the picture are written as 0. Returns false (dst untouched) for a format can_encode() rejects or a size below 1.
bool encode(uint32_t fmt, const uint8_t* rgba, int width, int height, uint8_t* dst);

}  // namespace fzgx::render::tex
