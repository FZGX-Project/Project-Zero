// Post-process smoothing, SMAA 1x (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): the pixel shader of its
// three passes, chosen by SMAA_PASS: 0 luma edge detection (display copy -> edges, RG8; pixels without an edge are
// discarded, the target was cleared to 0), 1 blending weights (edges + SMAA's area and search textures -> weights,
// RGBA8), 2 neighbourhood blending (display copy + weights -> the display image). Preset HIGH; every texture is sampled
// linear and clamped, the colours stay gamma-encoded (UNORM images: SMAA blends in gamma space).
#version 450
#extension GL_GOOGLE_include_directive : require
layout(push_constant) uniform PC {
  vec4 metrics;  // 1 / width, 1 / height, width, height of the picture
} pc;
#define SMAA_RT_METRICS pc.metrics
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_VS 0
#include "SMAA.hlsl"

layout(location = 0) in vec2 v_uv;
#if SMAA_PASS == 2
layout(location = 1) in vec4 v_offset;
#else
layout(location = 1) in vec4 v_offset[3];
#endif
#if SMAA_PASS == 1
layout(location = 4) in vec2 v_pixcoord;
#endif

#if SMAA_PASS == 0
layout(set = 0, binding = 0) uniform sampler2D color_tex;
layout(location = 0) out vec2 o_edges;
void main() { o_edges = SMAALumaEdgeDetectionPS(v_uv, v_offset, color_tex); }
#elif SMAA_PASS == 1
layout(set = 0, binding = 0) uniform sampler2D edges_tex;
layout(set = 0, binding = 1) uniform sampler2D area_tex;
layout(set = 0, binding = 2) uniform sampler2D search_tex;
layout(location = 0) out vec4 o_weights;
void main() {
  o_weights = SMAABlendingWeightCalculationPS(v_uv, v_pixcoord, v_offset, edges_tex, area_tex, search_tex, vec4(0.0));
}
#else
layout(set = 0, binding = 0) uniform sampler2D color_tex;
layout(set = 0, binding = 1) uniform sampler2D blend_tex;
layout(location = 0) out vec4 o_color;
void main() { o_color = SMAANeighborhoodBlendingPS(v_uv, v_offset, color_tex, blend_tex); }
#endif
