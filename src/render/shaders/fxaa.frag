// Post-process smoothing, FXAA (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): NVIDIA's FXAA 3.11, quality
// preset 39 (third_party/fxaa/fxaa.glsl: the GLSL port of Falcor 4.4's FXAA.slang), over a display copy. The source is
// the display copy as the copy shader made it (UNORM RGBA8, gamma-encoded), sampled linear and clamped; the target is
// the display image, of the same size.
#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC {
  vec4 metrics;  // 1 / width, 1 / height, width, height of the picture
} pc;
layout(location = 0) out vec4 o_color;

#include "fxaa.glsl"

void main() {
  // FXAA 3.11's default quality settings (sub-pixel 0.75, edge threshold 0.166, its minimum 0.0833, early exit)
  o_color = fxaa_pixel(src, gl_FragCoord.xy * pc.metrics.xy, pc.metrics.xy, 0.75, 0.166, 0.0833, true);
}
