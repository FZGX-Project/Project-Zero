// OpenGL 4.1 core version of src/render/shaders/post.vert (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"). A change to src/render/shaders/post.vert needs the same change here; then record
// the new SHA-256 of the Vulkan file in adapted_from.txt (ctest render_gl_shader_sync).
// Full-target triangle of the post-process smoothing passes (FXAA: fxaa.frag; docs/RENDERER.md "Post-process
// smoothing (FXAA, SMAA)"). The pixel shader works from gl_FragCoord: nothing to pass on.
#version 410 core
void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
