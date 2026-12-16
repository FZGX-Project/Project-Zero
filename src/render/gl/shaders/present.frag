// OpenGL 4.1 core version of src/render/shaders/present.frag (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"). A change to src/render/shaders/present.frag needs the same change here; then
// record the new SHA-256 of the Vulkan file in adapted_from.txt (ctest render_gl_shader_sync).
// The picture in the window (0.4.0; docs/RENDERER.md "The window's picture"; gl_present.cpp): the display copy
// scaled into the picture's rectangle of the window (the viewport; post.vert's full-target triangle), with the
// presentation options. Written from scratch (it uses no CAS / RCAS / FSR code). Every value is in the
// picture's own gamma-encoded 0..1 range (no linear-light conversion), as the window's blit has always worked.
//
// Two passes (pc.info.x):
//   0 scale: the source (the display copy) into the rectangle with the filter of pc.info.y - 0 smooth (bilinear, the
//     GPU's filtering), 1 smooth and even (area: every window pixel the average of the source pixels it covers, each
//     weighted by the part of it the window pixel covers), 2 sharp (nearest pixel: the source pixel under the window
//     pixel's centre);
//   1 sharpen: the source is the scaled picture of pass 0 (an image of the rectangle's size, read 1:1); a luma
//     unsharp mask over the 4 direct neighbours whose result is kept inside the 5 pixels' luma range plus a small
//     overshoot (so no bright or dark halos), the colour moved by the luma change (no colour fringes).
// Brightness (pc.info.z, in the last pass): out = in ^ e per channel, e = pc.params.y (black and white stay).
// (GL: the window's rows grow upwards; gl_present.cpp gives pc.rect.z = -1 and the picture's top edge as pc.rect.y.)
#version 410 core
uniform sampler2D src;  // texture unit 0
struct PC {  // GL: plain uniforms (glProgramUniform*) instead of push constants
  vec4 rect;    // x, y: the picture's top left corner in gl_FragCoord units; z: 1, or -1 when y grows upwards; w: 0
  vec4 size;    // the picture's width and height in the target, the source's width and height (pixels)
  vec4 params;  // sharpening strength 0..1, the brightness exponent, 0, 0
  uvec4 info;   // the pass (0 scale, 1 sharpen), the filter (0 smooth, 1 area, 2 sharp), brightness on (1), 0
};
uniform PC pc;
layout(location = 0) out vec4 o_color;

// Rec. 709 luma of a gamma-encoded colour (the weights only rank how bright the neighbours look)
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// Smooth and even (area): the source pixels the window pixel `p` covers, each weighted by the covered part of it
// (the overlap of the spans along x times along y).
vec3 area(ivec2 p) {
  vec2 r = pc.size.zw / pc.size.xy;  // source pixels per window pixel
  vec2 lo = vec2(p) * r, hi = lo + r;
  ivec2 a = max(ivec2(floor(lo)), ivec2(0));
  ivec2 b = min(ivec2(ceil(hi)) - 1, ivec2(pc.size.zw) - 1);
  vec3 sum = vec3(0.0);
  float total = 0.0;
  for (int y = a.y; y <= b.y; y++) {
    float wy = min(hi.y, float(y + 1)) - max(lo.y, float(y));
    for (int x = a.x; x <= b.x; x++) {
      float w = wy * (min(hi.x, float(x + 1)) - max(lo.x, float(x)));
      sum += w * texelFetch(src, ivec2(x, y), 0).rgb;
      total += w;
    }
  }
  return sum / total;
}

vec3 scaled(vec2 p) {
  if (pc.info.y == 1u) return area(ivec2(p));
  if (pc.info.y == 2u) {  // sharp: the source pixel under the centre
    ivec2 t = ivec2(floor(p * pc.size.zw / pc.size.xy));
    return texelFetch(src, clamp(t, ivec2(0), ivec2(pc.size.zw) - 1), 0).rgb;
  }
  return texture(src, p / pc.size.xy).rgb;  // smooth (the sampler filters bilinearly)
}

vec3 sharpened(ivec2 p) {
  ivec2 last = ivec2(pc.size.xy) - 1;
  vec3 c = texelFetch(src, p, 0).rgb;
  float yc = luma(c);
  float yn = luma(texelFetch(src, clamp(p + ivec2(0, -1), ivec2(0), last), 0).rgb);
  float ys = luma(texelFetch(src, clamp(p + ivec2(0, 1), ivec2(0), last), 0).rgb);
  float yw = luma(texelFetch(src, clamp(p + ivec2(-1, 0), ivec2(0), last), 0).rgb);
  float ye = luma(texelFetch(src, clamp(p + ivec2(1, 0), ivec2(0), last), 0).rgb);
  float lo = min(yc, min(min(yn, ys), min(yw, ye)));
  float hi = max(yc, max(max(yn, ys), max(yw, ye)));
  float s = pc.params.x;
  float detail = yc - 0.25 * (yn + ys + yw + ye);  // how much brighter than its neighbours
  float over = 0.1 * s * (hi - lo);                // the overshoot allowed beyond the neighbourhood's range
  float y2 = clamp(yc + 1.5 * s * detail, lo - over, hi + over);
  return clamp(c + (y2 - yc), 0.0, 1.0);
}

void main() {
  // the pixel's place in the picture, from its top left corner (window pixel centres at .5)
  vec2 p = (gl_FragCoord.xy - pc.rect.xy) * vec2(1.0, pc.rect.z);
  vec3 c = pc.info.x == 1u ? sharpened(ivec2(p)) : scaled(p);
  if (pc.info.z != 0u) c = pow(c, vec3(pc.params.y));
  o_color = vec4(c, 1.0);
}
