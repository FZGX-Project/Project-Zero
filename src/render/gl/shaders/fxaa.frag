// OpenGL 4.1 core version of src/render/shaders/fxaa.frag (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"): a plain uniform for the push constants. The #include is expanded when the
// shader is embedded (embed_glsl.cmake), which also drops the #extension line. A change to src/render/shaders/fxaa.frag
// needs the same change here; then record the new SHA-256 of the Vulkan file in adapted_from.txt.
// Post-process smoothing, FXAA (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): NVIDIA's FXAA 3.11, quality
// preset 39 (third_party/fxaa/fxaa.glsl: the GLSL port of Falcor 4.4's FXAA.slang), over a display copy. The source is
// the display copy as the copy shader made it (UNORM RGBA8, gamma-encoded), sampled linear and clamped; the target is
// the display image, of the same size. Rows: gl_FragCoord.y counts from the image's row 0 as Vulkan's does.
#version 410 core
#extension GL_GOOGLE_include_directive : require
uniform sampler2D src;
uniform vec4 u_metrics;  // 1 / width, 1 / height, width, height of the picture
out vec4 o_color;

#include "fxaa.glsl"

void main() {
  // FXAA 3.11's default quality settings (sub-pixel 0.75, edge threshold 0.166, its minimum 0.0833, early exit)
  o_color = fxaa_pixel(src, gl_FragCoord.xy * u_metrics.xy, u_metrics.xy, 0.75, 0.166, 0.0833, true);
}
