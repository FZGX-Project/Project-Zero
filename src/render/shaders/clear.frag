// EFB clear: constant colour (the pipeline's write mask selects the channels); depth comes from the vertex.
#version 450
layout(push_constant) uniform PC {
  vec4 color;
  vec4 b;
  vec4 c;
  uvec4 d;
} pc;
layout(location = 0) out vec4 o_color;
void main() { o_color = pc.color; }
