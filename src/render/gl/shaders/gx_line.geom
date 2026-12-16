// OpenGL only (no Vulkan counterpart): wide lines. A forward-compatible GL core context (the macOS kind) has no lines
// wider than one pixel (glLineWidth > 1 is an error), so lines wider than that are drawn as rectangles of that width
// centred on the segment, without caps: what Vulkan draws for its wide lines on the test PC (strict lines;
// measured against its frame dumps: minor-axis parallelograms and capped rectangles both differ more). Only single
// pixels at the joints of line strips differ (rasterization rules of triangles vs lines). gx.vert -> here -> gx.frag;
// the Varyings block is passed on unchanged.
//
// Vulkan clips a line before it widens it: a segment that crosses the near plane is cut there first (its varyings
// interpolated as the clipper does), otherwise the end behind the eye would turn the rectangle's direction around. The
// rectangle's own triangles are then clipped as usual (they lie in the plane of the clipped segment's ends).
#version 410 core

layout(lines) in;
layout(triangle_strip, max_vertices = 4) out;

in Varyings {
  vec4 v_c0;
  vec4 v_c1;
  vec3 v_tc[8];
} vin[];

out Varyings {
  vec4 v_c0;
  vec4 v_c1;
  vec3 v_tc[8];
};

uniform vec4 u_line;  // x: line width, yz: viewport width, height (all in EFB pixels)

// signed distance to the near plane in clip space (gx.vert: z >= 0 with clip control, z >= -w without)
float near_distance(vec4 p) {
#ifdef FZGX_CLIP_ZERO_ONE
  return p.z;
#else
  return p.z + p.w;
#endif
}

// an end of the segment (i: 0 or 1) moved to the point at t (its varyings interpolated; exact when unmoved), offset
// across the segment by `off` (normalised device coordinates)
void emit(int i, float t, bool moved, vec4 p, vec2 off) {
  gl_Position = vec4(p.xy + off * p.w, p.zw);
  if (moved) {
    v_c0 = mix(vin[0].v_c0, vin[1].v_c0, t);
    v_c1 = mix(vin[0].v_c1, vin[1].v_c1, t);
    for (int k = 0; k < 8; k++) v_tc[k] = mix(vin[0].v_tc[k], vin[1].v_tc[k], t);
  } else {
    v_c0 = vin[i].v_c0;
    v_c1 = vin[i].v_c1;
    for (int k = 0; k < 8; k++) v_tc[k] = vin[i].v_tc[k];
  }
  EmitVertex();
}

void main() {
  vec4 p0 = gl_in[0].gl_Position, p1 = gl_in[1].gl_Position;
  float d0 = near_distance(p0), d1 = near_distance(p1);
  if (d0 < 0.0 && d1 < 0.0) return;  // wholly on the eye's side of the near plane: nothing to draw
  float t0 = 0.0, t1 = 1.0;
  if (d0 < 0.0) t0 = d0 / (d0 - d1);
  if (d1 < 0.0) t1 = d0 / (d0 - d1);
  vec4 e0 = d0 < 0.0 ? mix(p0, p1, t0) : p0;
  vec4 e1 = d1 < 0.0 ? mix(p0, p1, t1) : p1;
  if (e0.w <= 0.0 || e1.w <= 0.0) return;  // (not a projection the near plane bounds: nothing sensible to widen)
  vec2 vp = max(u_line.yz, vec2(1.0));
  // the segment's direction in pixels; the offset is half the width across it, in normalised device coordinates
  vec2 d = (e1.xy / e1.w - e0.xy / e0.w) * vp;
  vec2 n = dot(d, d) > 0.0 ? normalize(vec2(-d.y, d.x)) : vec2(0.0, 1.0);
  vec2 off = n * u_line.x / vp;
  emit(0, t0, d0 < 0.0, e0, off);
  emit(0, t0, d0 < 0.0, e0, -off);
  emit(1, t1, d1 < 0.0, e1, off);
  emit(1, t1, d1 < 0.0, e1, -off);
  EndPrimitive();
}
