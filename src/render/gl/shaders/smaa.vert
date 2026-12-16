// OpenGL 4.1 core version of src/render/shaders/smaa.vert (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"): a plain uniform for the push constants, varyings matched by name. The #include
// is expanded when the shader is embedded (embed_glsl.cmake), which also drops the #extension line; SMAA_PASS is
// defined by the backend (gl_postaa.cpp). A change to src/render/shaders/smaa.vert needs the same change here; then
// record the new SHA-256 of the Vulkan file in adapted_from.txt.
// Post-process smoothing, SMAA 1x (docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): the vertex shader of its
// three passes, chosen by SMAA_PASS (0: luma edge detection, 1: blending weights, 2: neighbourhood blending), the
// functions of third_party/smaa/SMAA.hlsl (Jimenez et al., MIT; used unchanged) on a full-target triangle. Every image
// of the renderer has its top row first, as Direct3D's, which SMAA's area and search textures are made for (OpenGL's
// clip y -1 is the image's row 0 here, as Vulkan's).
#version 410 core
#extension GL_GOOGLE_include_directive : require
uniform vec4 u_metrics;  // 1 / width, 1 / height, width, height of the picture
#define SMAA_RT_METRICS u_metrics
#define SMAA_GLSL_4
#define SMAA_PRESET_HIGH
#define SMAA_INCLUDE_PS 0
#include "SMAA.hlsl"

out vec2 v_uv;
#if SMAA_PASS == 2
out vec4 v_offset;
#else
out vec4 v_offset[3];
#endif
#if SMAA_PASS == 1
out vec2 v_pixcoord;
#endif

void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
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
