// OpenGL 4.1 core version of src/render/shaders/gx.vert (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"). A change to src/render/shaders/gx.vert needs the same change here; then record
// the new SHA-256 of the Vulkan file in adapted_from.txt (ctest render_gl_shader_sync).
// GX transform and lighting as a vertex shader. Reads the VertexUniforms block of uniforms.h.
#version 410 core

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_nrm;
layout(location = 2) in vec3 in_bin;
layout(location = 3) in vec3 in_tan;
layout(location = 4) in vec4 in_c0;
layout(location = 5) in vec4 in_c1;
layout(location = 6) in vec4 in_t01;
layout(location = 7) in vec4 in_t23;
layout(location = 8) in vec4 in_t45;
layout(location = 9) in vec4 in_t67;
layout(location = 10) in uvec4 in_m0;  // position matrix row, texture matrix rows 0..2
layout(location = 11) in uvec4 in_m1;  // texture matrix rows 3..6
layout(location = 12) in uvec4 in_m2;  // texture matrix row 7, flags

layout(std140) uniform VU {  // uniform block binding 0 (glUniformBlockBinding)
  vec4 posmtx[68];
  vec4 nrmmtx[32];
  vec4 postmtx[64];
  vec4 lights[40];
  vec4 proj[2];
  vec4 amb[2];
  vec4 mat[2];
  uvec4 chan_ctrl;
  uvec4 texgen[8];
  uvec4 counts;
  vec4 raster;  // line width, point size (internal pixels), viewport width, height
  vec4 tex_offset;
} vu;

// GL: the outputs form one interface block without instance name (the wide-line geometry shader gx_line.geom passes
// it on; the members are used by their names as in the Vulkan shader)
out Varyings {
  vec4 v_c0;
  vec4 v_c1;
  vec3 v_tc[8];
};

// GL: -1 flips y for a viewport of negative height (GL viewports cannot be negative, gl_draw.cpp)
uniform float u_ysign;

float nm(uint i) { return vu.nrmmtx[i >> 2][i & 3u]; }

vec4 light_sum(uint ctl, vec3 vpos, vec3 n) {
  vec4 acc = vec4(0.0);
  uint mask = (ctl >> 3) & 255u;
  uint diff = (ctl >> 11) & 3u;
  uint attn = (ctl >> 13) & 3u;
  for (uint i = 0u; i < 8u; i++) {
    if ((mask & (1u << i)) == 0u) continue;
    vec4 col = vu.lights[i * 5u + 0u];
    vec3 ca = vu.lights[i * 5u + 1u].xyz;
    vec3 ka = vu.lights[i * 5u + 2u].xyz;
    vec3 lpos = vu.lights[i * 5u + 3u].xyz;
    vec3 ldir = vu.lights[i * 5u + 4u].xyz;
    vec3 l = lpos - vpos;
    float d2 = dot(l, l);
    float d = sqrt(d2);
    vec3 ln = d > 0.0 ? l / d : vec3(0.0);
    float att = 1.0;
    if (attn == 2u) {  // spot: angular and distance attenuation
      float c = max(0.0, dot(ln, ldir));
      float den = ka.x + ka.y * d + ka.z * d2;
      att = den != 0.0 ? max(0.0, ca.x + ca.y * c + ca.z * c * c) / den : 0.0;
    } else if (attn == 1u) {  // specular: half-angle vector in the direction slot
      float c = dot(n, ln) > 0.0 ? max(0.0, dot(n, ldir)) : 0.0;
      float den = ka.x + ka.y * c + ka.z * c * c;
      att = den != 0.0 ? max(0.0, ca.x + ca.y * c + ca.z * c * c) / den : 0.0;
    }
    float df = 1.0;
    if (diff == 1u) df = dot(n, ln);
    else if (diff == 2u) df = max(0.0, dot(n, ln));
    acc += col * (att * df);
  }
  return acc;
}

vec4 channel(uint idx, vec4 vcol, vec3 vpos, vec3 n) {
  uint cc = vu.chan_ctrl[idx], ac = vu.chan_ctrl[2u + idx];
  vec3 m = (cc & 2u) != 0u ? vcol.rgb : vu.mat[idx].rgb;
  vec3 rgb = m;
  if ((cc & 1u) != 0u) {
    vec3 a = (cc & 4u) != 0u ? vcol.rgb : vu.amb[idx].rgb;
    rgb = m * clamp(a + light_sum(cc, vpos, n).rgb, 0.0, 1.0);
  }
  float ma = (ac & 2u) != 0u ? vcol.a : vu.mat[idx].a;
  float alpha = ma;
  if ((ac & 1u) != 0u) {
    float aa = (ac & 4u) != 0u ? vcol.a : vu.amb[idx].a;
    alpha = ma * clamp(aa + light_sum(ac, vpos, n).a, 0.0, 1.0);
  }
  return vec4(rgb, alpha);
}

vec3 xform3(uint row, vec4 v) {
  return vec3(dot(vu.posmtx[row], v), dot(vu.posmtx[row + 1u], v), dot(vu.posmtx[row + 2u], v));
}

vec3 nrm_xform(uint r, vec3 v) {
  uint b = (r & 31u) * 3u;
  return vec3(dot(vec3(nm(b), nm(b + 1u), nm(b + 2u)), v), dot(vec3(nm(b + 3u), nm(b + 4u), nm(b + 5u)), v),
              dot(vec3(nm(b + 6u), nm(b + 7u), nm(b + 8u)), v));
}

void main() {
  uint prow = min(in_m0.x, 61u);
  vec3 vpos = xform3(prow, vec4(in_pos, 1.0));
  vec3 n = nrm_xform(prow, in_nrm);
  n = dot(n, n) > 0.0 ? normalize(n) : n;

  vec4 p01 = vu.proj[0], p45 = vu.proj[1];
  vec4 clip;
  if (p45.z != 0.0)
    clip = vec4(p01.x * vpos.x + p01.y, p01.z * vpos.y + p01.w, p45.x * vpos.z + p45.y, 1.0);
  else
    clip = vec4(p01.x * vpos.x + p01.y * vpos.z, p01.z * vpos.y + p01.w * vpos.z, p45.x * vpos.z + p45.y, -vpos.z);
  // GX: y up, z in [-w, 0] -> Vulkan: y down, z in [0, w]. z is pulled towards 0 by a relative 1e-7 (as Dolphin
  // does): the console keeps geometry that the clipper's limited precision sees on the near plane, such as the movie
  // picture of the movie module (z = 0.0001 with near 0 and far 1000: clip z = -1.0000001 w).
  // GL: y is flipped exactly as for Vulkan, so the EFB is stored with its top row first as in the Vulkan backend
  // (copies, peeks and readbacks read the same rows; only the present to the window flips). With clip control
  // (FZGX_CLIP_ZERO_ONE: glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)) z is Vulkan's; GL's default clip space has z in
  // [-w, w], so z becomes 2 z - w there (the same depth after the viewport transform).
#ifdef FZGX_CLIP_ZERO_ONE
  gl_Position = vec4(clip.x, -clip.y * u_ysign, clip.z * (1.0 - 1e-7) + clip.w, clip.w);
#else
  gl_Position = vec4(clip.x, -clip.y * u_ysign, 2.0 * (clip.z * (1.0 - 1e-7)) + clip.w, clip.w);
#endif
  gl_PointSize = max(vu.raster.y, 1.0);

  uint nchan = vu.counts.x;
  v_c0 = nchan > 0u ? channel(0u, in_c0, vpos, n) : in_c0;
  v_c1 = nchan > 1u ? channel(1u, in_c1, vpos, n) : in_c1;

  uint ntex = vu.counts.y;
  uint tmi[8] = uint[8](in_m0.y, in_m0.z, in_m0.w, in_m1.x, in_m1.y, in_m1.z, in_m1.w, in_m2.x);
  vec2 tcs[8] = vec2[8](in_t01.xy, in_t01.zw, in_t23.xy, in_t23.zw, in_t45.xy, in_t45.zw, in_t67.xy, in_t67.zw);
  for (uint i = 0u; i < 8u; i++) {
    v_tc[i] = vec3(0.0, 0.0, 1.0);
    if (i >= ntex) continue;
    uvec4 tg = vu.texgen[i];
    uint type = tg.x & 15u, src = (tg.x >> 4) & 31u;
    bool norm = ((tg.x >> 9) & 1u) != 0u;
    vec4 s = vec4(0.0, 0.0, 1.0, 1.0);
    if (src == 0u) s = vec4(in_pos, 1.0);
    else if (src == 1u) s = vec4(in_nrm, 1.0);
    else if (src == 2u) s = vec4(in_bin, 1.0);
    else if (src == 3u) s = vec4(in_tan, 1.0);
    else if (src >= 4u && src <= 11u) s = vec4(tcs[src - 4u], 1.0, 1.0);
    vec3 tc;
    if (type <= 1u) {  // matrix texgen (3x4 / 2x4) followed by the post-transform matrix
      uint row = min(tmi[i], 61u);
      tc = vec3(dot(vu.posmtx[row], s), dot(vu.posmtx[row + 1u], s), type == 0u ? dot(vu.posmtx[row + 2u], s) : 1.0);
      if (norm) tc = normalize(tc);
      uint post = min(tg.y, 61u);
      vec4 t4 = vec4(tc, 1.0);
      tc = vec3(dot(vu.postmtx[post], t4), dot(vu.postmtx[post + 1u], t4), dot(vu.postmtx[post + 2u], t4));
    } else if (type <= 9u) {  // emboss: shift the source coordinates by the light direction (tangent space)
      uint srcc = src >= 12u ? min(src - 12u, 7u) : 0u;
      vec3 base = v_tc[srcc];
      uint li = type - 2u;
      vec3 l = normalize(vu.lights[li * 5u + 3u].xyz - vpos);
      vec3 b = normalize(nrm_xform(prow, in_bin)), t = normalize(nrm_xform(prow, in_tan));
      tc = vec3(base.xy / (base.z != 0.0 ? base.z : 1.0) + vec2(dot(l, t), dot(l, b)) * 0.0625, 1.0);
    } else {  // SRTG: colour channel as coordinates
      vec4 c = src == 20u ? v_c1 : v_c0;
      tc = vec3(c.r, c.g, 1.0);
    }
    v_tc[i] = tc;
  }
}
