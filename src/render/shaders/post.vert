// Full-target triangle of the post-process smoothing passes (FXAA: fxaa.frag; docs/RENDERER.md "Post-process
// smoothing (FXAA, SMAA)"). The pixel shader works from gl_FragCoord: nothing to pass on.
#version 450
void main() {
  vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
