// OpenGL 4.1 core version of src/render/shaders/smaa.frag (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"): a plain uniform for the push constants, samplers set to units 0..2 by the
// backend, varyings matched by name. The #include is expanded when the shader is embedded (embed_glsl.cmake), which
// also drops the #extension line; SMAA_PASS is defined by the backend (gl_postaa.cpp). A change to
// src/render/shaders/smaa.frag needs the same change here; then record the new SHA-256 of the Vulkan file in
// adapted_from.txt.
// Post-process smoothing, SMAA 1x (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): the pixel shader of its
// three passes, chosen by SMAA_PASS: 0 luma edge detection (display copy -> edges, RG8; pixels without an edge are
// discarded, the target was cleared to 0), 1 blending weights (edges + SMAA's area and search textures -> weights,
// RGBA8), 2 neighbourhood blending (display copy + weights -> the display image). Preset HIGH; every texture is sampled
// linear and clamped, the colours stay gamma-encoded (UNORM images: SMAA blends in gamma space).
#version 410 core
#extension GL_GOOGLE_include_directive : require
uniform vec4 u_metrics;  // 1 / width, 1 / height, width, height of the picture
#define SMAA_RT_METRICS u_metrics
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_VS 0
#include "SMAA.hlsl"

in vec2 v_uv;
#if SMAA_PASS == 2
in vec4 v_offset;
#else
in vec4 v_offset[3];
#endif
#if SMAA_PASS == 1
in vec2 v_pixcoord;
#endif

#if SMAA_PASS == 0
uniform sampler2D color_tex;
out vec2 o_edges;
void main() { o_edges = SMAALumaEdgeDetectionPS(v_uv, v_offset, color_tex); }
#elif SMAA_PASS == 1
uniform sampler2D edges_tex;
uniform sampler2D area_tex;
uniform sampler2D search_tex;
out vec4 o_weights;
void main() {
  o_weights = SMAABlendingWeightCalculationPS(v_uv, v_pixcoord, v_offset, edges_tex, area_tex, search_tex, vec4(0.0));
}
#else
uniform sampler2D color_tex;
uniform sampler2D blend_tex;
out vec4 o_color;
void main() { o_color = SMAANeighborhoodBlendingPS(v_uv, v_offset, color_tex, blend_tex); }
#endif
