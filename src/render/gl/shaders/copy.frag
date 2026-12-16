// OpenGL 4.1 core version of src/render/shaders/copy.frag (the Vulkan backend's): the same code with GL declarations
// (docs/RENDERER.md "OpenGL backend"). A change to src/render/shaders/copy.frag needs the same change here; then record
// the new SHA-256 of the Vulkan file in adapted_from.txt (ctest render_gl_shader_sync).
// EFB copy: converts the EFB (colour or depth) to what a texture of the copy format samples as, or
// to the display picture (gamma, vertical filter).
#version 410 core
uniform sampler2D efb_color;  // texture unit 0
uniform sampler2D efb_depth;  // texture unit 1 (the depth texture: .r)
struct PC {  // GL: plain uniforms (glProgramUniform*) instead of push constants
  vec4 src;    // x, y, w, h in internal EFB pixels
  vec4 inv;    // 1 / EFB width, 1 / EFB height (internal), internal pixels per native pixel vertically, gamma
  vec4 vf;     // vertical filter weights: line above, line, line below; w: 0 (copy.vert: the depth of the triangle)
  uvec4 info;  // format, flags (bit0 depth, bit1 intensity, bit2 EFB without alpha, bit3 2x2 box, bit4 filter,
              // bit5 console colours: 6 bits a channel, bit6 ... with the console's dithering), internal pixels per
              // native pixel horizontally
};
uniform PC pc;
in vec2 v_uv;
layout(location = 0) out vec4 o_color;

float q(float v, float levels) { return floor(v * levels + 0.5) / levels; }

// Console colours (0.4.0; docs/RENDERER.md "Console colours"; render.h set_console_colour): the colour as the console's
// RGBA6 EFB holds it - 6 bits a channel, the colour channels with the console's 2x2 ordered dithering when the game
// asks for it (bit 6): an offset of 0, 2, 3 or 1 (by the native pixel's x and y parity) added to the 8-bit value less
// its top 2 bits before the lowest 2 bits are dropped (the behaviour Dolphin's pixel shader documents for RGBA6 with
// dithering; no code taken). One dither cell per native (console) pixel `n` of the EFB. Read back as the console's
// copies expand 6 bits to 8: (q << 2) | (q >> 4).
vec4 six_bit(vec4 c, vec2 px) {
  uvec4 c8 = uvec4(clamp(c, 0.0, 1.0) * 255.0 + 0.5);
  uvec3 q;
  if ((pc.info.y & 64u) != 0u) {
    uvec2 n = uvec2(floor(px / vec2(float(pc.info.z), pc.inv.z)));
    uint d = ((n.x ^ n.y) & 1u) * 2u + (n.y & 1u);
    q = ((c8.rgb - (c8.rgb >> 6u)) + d) >> 2u;
  } else {
    q = c8.rgb >> 2u;
  }
  uint qa = c8.a >> 2u;
  return vec4(vec3((q << 2u) | (q >> 4u)), float((qa << 2u) | (qa >> 4u))) / 255.0;
}

vec4 color_at(vec2 px) {
  vec4 c = texture(efb_color, px * pc.inv.xy);
  if ((pc.info.y & 4u) != 0u) c.a = 1.0;
  if ((pc.info.y & 32u) != 0u) c = six_bit(c, px);
  return c;
}

void main() {
  vec2 px = pc.src.xy + v_uv * pc.src.zw;
  uint fmt = pc.info.x, flags = pc.info.y;
  float s = pc.inv.z, sx = float(pc.info.z);
  if ((flags & 1u) != 0u) {  // depth source: the 24-bit value split into bytes
    float z = texture(efb_depth, px * pc.inv.xy).r;
    uint z24 = min(uint(clamp(z, 0.0, 1.0) * 16777215.0 + 0.5), 16777215u);
    float hi = float((z24 >> 16) & 255u) / 255.0, mid = float((z24 >> 8) & 255u) / 255.0;
    float lo = float(z24 & 255u) / 255.0;
    if (fmt == 0x11u) o_color = vec4(hi);                  // Z8
    else if (fmt == 0x39u) o_color = vec4(mid);            // Z8M
    else if (fmt == 0x3Au) o_color = vec4(lo);             // Z8L
    else if (fmt == 0x30u) o_color = vec4(q(hi, 15.0));    // Z4
    else if (fmt == 0x13u) o_color = vec4(vec3(mid), hi);  // Z16 (IA8 layout: A = high byte)
    else if (fmt == 0x3Cu) o_color = vec4(vec3(lo), mid);  // Z16L
    else o_color = vec4(hi, mid, lo, 1.0);                 // Z24X8
    return;
  }
  vec4 c;
  if ((flags & 8u) != 0u) {  // mipmap copy: 2x2 box filter of native pixels
    vec2 h = 0.5 * vec2(sx, s);
    c = 0.25 * (color_at(px + vec2(-h.x, -h.y)) + color_at(px + vec2(h.x, -h.y)) + color_at(px + vec2(-h.x, h.y)) +
                color_at(px + vec2(h.x, h.y)));
  } else if ((flags & 16u) != 0u) {
    c = pc.vf.x * color_at(px - vec2(0.0, s)) + pc.vf.y * color_at(px) + pc.vf.z * color_at(px + vec2(0.0, s));
  } else {
    c = color_at(px);
  }
  if (pc.inv.w != 1.0) c.rgb = pow(c.rgb, vec3(1.0 / pc.inv.w));
  float y = clamp(dot(c.rgb, vec3(0.257, 0.504, 0.098)) + 16.0 / 255.0, 0.0, 1.0);
  bool inten = (flags & 2u) != 0u;
  switch (fmt) {
    case 0x0u:
    case 0x20u: o_color = vec4(q(inten ? y : c.r, 15.0)); break;  // I4 / R4
    case 0x1u:
    case 0x28u: o_color = vec4(inten ? y : c.r); break;  // I8 / R8
    case 0x2u:
    case 0x22u: o_color = vec4(vec3(q(inten ? y : c.r, 15.0)), q(c.a, 15.0)); break;  // IA4 / RA4
    case 0x3u:
    case 0x23u: o_color = vec4(vec3(inten ? y : c.r), c.a); break;  // IA8 / RA8
    case 0x4u: o_color = vec4(q(c.r, 31.0), q(c.g, 63.0), q(c.b, 31.0), 1.0); break;  // RGB565
    case 0x5u:  // RGB5A3: the console's rule (0.8.1; docs/RENDERER.md "Copies to RGB5A3"): opaque
                // with 5-bit colour when the 3-bit alpha would be 7 (alpha 0xE0..0xFF), else 4-bit colour and 3-bit alpha
      if (uint(c.a * 255.0 + 0.5) >= 224u) o_color = vec4(q(c.r, 31.0), q(c.g, 31.0), q(c.b, 31.0), 1.0);
      else o_color = vec4(q(c.r, 15.0), q(c.g, 15.0), q(c.b, 15.0), q(c.a, 7.0));
      break;
    case 0x27u: o_color = vec4(c.a); break;               // A8
    case 0x29u: o_color = vec4(c.g); break;               // G8
    case 0x2Au: o_color = vec4(c.b); break;               // B8
    case 0x2Bu: o_color = vec4(vec3(c.g), c.r); break;    // RG8 (IA8 layout: A = R)
    case 0x2Cu: o_color = vec4(vec3(c.b), c.g); break;    // GB8
    default: o_color = c; break;                          // RGBA8, display copies
  }
}
