// Post-process smoothing, SMAA 1x (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): the vertex shader of its
// three passes, chosen by SMAA_PASS (0: luma edge detection, 1: blending weights, 2: neighbourhood blending), the
// functions of third_party/smaa/SMAA.hlsl (Jimenez et al., MIT; used unchanged) on a full-target triangle. Every image
// of the renderer has its top row first, as Direct3D's, which SMAA's area and search textures are made for.
#version 450
#extension GL_GOOGLE_include_directive : require
layout(push_constant) uniform PC {
  vec4 metrics;  // 1 / width, 1 / height, width, height of the picture
} pc;
#define SMAA_RT_METRICS pc.metrics
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_PS 0
#include "SMAA.hlsl"

layout(location = 0) out vec2 v_uv;
#if SMAA_PASS == 2
layout(location = 1) out vec4 v_offset;
#else
layout(location = 1) out vec4 v_offset[3];
#endif
#if SMAA_PASS == 1
layout(location = 4) out vec2 v_pixcoord;
#endif

void main() {
  vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  v_uv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
#if SMAA_PASS == 0
  SMAAEdgeDetectionVS(p, v_offset);
#elif SMAA_PASS == 1
  SMAABlendingWeightCalculationVS(p, v_pixcoord, v_offset);
#else
  SMAANeighborhoodBlendingVS(p, v_offset);
#endif
}
