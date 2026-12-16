// Full-target triangle for EFB copies and clears; v_uv covers [0, 1] over the target.
#version 450
layout(push_constant) uniform PC {
  vec4 a;
  vec4 b;
  vec4 c;  // clears: depth in c.w
  uvec4 d;
} pc;
layout(location = 0) out vec2 v_uv;
void main() {
  vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  v_uv = p;
  gl_Position = vec4(p * 2.0 - 1.0, pc.c.w, 1.0);
}
