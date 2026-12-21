// GX texture environment (TEV, up to 16 stages, indirect texturing), alpha test, z texture and fog
// as an uber shader. Reads the PixelUniforms block of uniforms.h; colour math is done on integers
// like the console (8-bit a/b/c inputs, signed 11-bit registers).
#version 450

layout(set = 0, binding = 1, std140) uniform PU {
  uvec4 stage[16];
  ivec4 regs[4];
  ivec4 konst[4];
  uvec4 swap[4];
  uvec4 alpha_test;
  uvec4 misc;
  vec4 fog;
  uvec4 fog_info;
  vec4 fog_color;
  uvec4 fog_range[3];
  uvec4 ind_order[4];
  ivec4 ind_mtx[6];
  uvec4 pe;
  vec4 texsize[8];
  vec4 efb;
} pu;

layout(set = 0, binding = 2) uniform sampler2D tex[8];

// PER_SAMPLE (supersampling's versions, Linux: vulkan/vk_msaa.cpp): the inputs are interpolated at each sample's own
// position. Sample shading alone lets a driver interpolate them once per pixel (Mesa's do), and then every sample of a
// pixel reads the same texel and the alpha test keeps or drops them all.
#ifdef PER_SAMPLE
#define PER_PIXEL_OR_SAMPLE sample
#else
#define PER_PIXEL_OR_SAMPLE
#endif
layout(location = 0) PER_PIXEL_OR_SAMPLE in vec4 v_c0;
layout(location = 1) PER_PIXEL_OR_SAMPLE in vec4 v_c1;
layout(location = 2) PER_PIXEL_OR_SAMPLE in vec3 v_tc[8];

#ifdef DUAL_SRC
// Constant destination alpha (GXSetDstAlpha; docs/RENDERER.md "Constant destination alpha"): the EFB gets the
// constant as its alpha whatever the blending, while the blend factors of the colour use the TEV's alpha, the
// second output of dual-source blending (SRC1_ALPHA): the console's rule (0.8.1, P-860).
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blend;
#else
layout(location = 0) out vec4 o_color;
#endif

#ifdef METAL
// false: the alpha test keeps every pixel, and the shader has no discard (vk_pipelines.cpp make_gx_pipeline)
layout(constant_id = 0) const bool kAlphaTest = true;
// macOS: what Metal's samplers and blending do not have, per draw (vulkan/vk_draw.cpp MetalPush)
layout(push_constant) uniform MetalPush {
  vec4 lod_bias[2];  // the texture maps' detail level biases (a Vulkan sampler's mipLodBias)
  uint white;        // the colour is white: the logic op "invert" is done by blending (1 - destination)
} mp;
ivec4 sample_map(uint map, vec2 uv) {
  return ivec4(round(texture(tex[map], uv, mp.lod_bias[map >> 2][map & 3u]) * 255.0));
}
#else
ivec4 sample_map(uint map, vec2 uv) { return ivec4(round(texture(tex[map], uv) * 255.0)); }
#endif

ivec4 swz(ivec4 v, uint t) {
  uvec4 s = pu.swap[t];
  return ivec4(v[s.x], v[s.y], v[s.z], v[s.w]);
}

int kfrac(uint sel) { return int(round(float(8u - sel) * 255.0 / 8.0)); }

ivec3 konst_c(uint sel) {
  if (sel < 8u) return ivec3(kfrac(sel));
  if (sel >= 12u && sel <= 15u) return pu.konst[sel - 12u].rgb;
  if (sel >= 16u && sel <= 19u) return ivec3(pu.konst[sel - 16u].r);
  if (sel >= 20u && sel <= 23u) return ivec3(pu.konst[sel - 20u].g);
  if (sel >= 24u && sel <= 27u) return ivec3(pu.konst[sel - 24u].b);
  if (sel >= 28u) return ivec3(pu.konst[sel - 28u].a);
  return ivec3(0);
}

int konst_a(uint sel) {
  if (sel < 8u) return kfrac(sel);
  if (sel >= 16u && sel <= 19u) return pu.konst[sel - 16u].r;
  if (sel >= 20u && sel <= 23u) return pu.konst[sel - 20u].g;
  if (sel >= 24u && sel <= 27u) return pu.konst[sel - 24u].b;
  if (sel >= 28u) return pu.konst[sel - 28u].a;
  return 0;
}

bool alpha_cmp(uint f, int a, int r) {
  switch (f) {
    case 0u: return false;
    case 1u: return a < r;
    case 2u: return a == r;
    case 3u: return a <= r;
    case 4u: return a > r;
    case 5u: return a != r;
    case 6u: return a >= r;
    default: return true;
  }
}

int bias_of(uint b) { return b == 1u ? 128 : (b == 2u ? -128 : 0); }

int scale_i(int v, uint s) { return s == 1u ? v * 2 : (s == 2u ? v * 4 : (s == 3u ? (v >> 1) : v)); }

ivec3 scale3(ivec3 v, uint s) { return ivec3(scale_i(v.x, s), scale_i(v.y, s), scale_i(v.z, s)); }

int lerp8(int a, int b, int c) {
  int cc = c + (c >> 7);
  return (a * (256 - cc) + b * cc + 128) >> 8;
}

int cmp_value(ivec3 v, uint op) {
  if (op < 2u) return v.r;
  if (op < 4u) return (v.g << 8) | v.r;
  return (v.b << 16) | (v.g << 8) | v.r;
}

#ifdef METAL
// The TEV combiners' inputs without the arrays ci / ai below, which cost Apple's GPUs time (as NVIDIA's OpenGL on
// Linux: gl/shaders/gx_linux.frag has the same two functions).
// a TEV stage's colour input (the selector's 16 values: the registers' colour and alpha, texture, rasterised colour,
// 1, 1/2, konstant, 0)
ivec3 tev_color_input(uint sel, ivec4 r[4], ivec4 texc, ivec4 rasc, ivec3 kc) {
  switch (sel) {
    case 0u: return r[0].rgb;
    case 1u: return ivec3(r[0].a);
    case 2u: return r[1].rgb;
    case 3u: return ivec3(r[1].a);
    case 4u: return r[2].rgb;
    case 5u: return ivec3(r[2].a);
    case 6u: return r[3].rgb;
    case 7u: return ivec3(r[3].a);
    case 8u: return texc.rgb;
    case 9u: return ivec3(texc.a);
    case 10u: return rasc.rgb;
    case 11u: return ivec3(rasc.a);
    case 12u: return ivec3(255);
    case 13u: return ivec3(128);
    case 14u: return kc;
    default: return ivec3(0);
  }
}

// a TEV stage's alpha input (the selector's 8 values: the registers' alpha, texture, rasterised alpha, konstant, 0)
int tev_alpha_input(uint sel, ivec4 r[4], ivec4 texc, ivec4 rasc, int ka) {
  switch (sel) {
    case 0u: return r[0].a;
    case 1u: return r[1].a;
    case 2u: return r[2].a;
    case 3u: return r[3].a;
    case 4u: return texc.a;
    case 5u: return rasc.a;
    case 6u: return ka;
    default: return 0;
  }
}
#endif

void main() {
  ivec4 r[4] = ivec4[4](pu.regs[0], pu.regs[1], pu.regs[2], pu.regs[3]);
  ivec4 c0 = ivec4(round(clamp(v_c0, 0.0, 1.0) * 255.0));
  ivec4 c1 = ivec4(round(clamp(v_c1, 0.0, 1.0) * 255.0));

  // indirect texture lookups (s, t, u = alpha, blue, green of the indirect texture)
  ivec3 ind[4] = ivec3[4](ivec3(0), ivec3(0), ivec3(0), ivec3(0));
  uint nind = min(pu.misc.y, 4u);
  for (uint i = 0u; i < nind; i++) {
    uvec4 o = pu.ind_order[i];
    if (o.y >= 8u) continue;
    vec3 t = v_tc[o.x & 7u];
    vec2 uv = t.xy / (t.z != 0.0 ? t.z : 1.0);
    uv /= vec2(float(1u << o.z), float(1u << o.w));
    ivec4 s = sample_map(o.y, uv);
    ind[i] = ivec3(s.a, s.b, s.g);
  }

  uint ntev = clamp(pu.misc.x, 1u, 16u);
  vec2 tevcoord = vec2(0.0);
  ivec4 last_tex = ivec4(255);
  uint cdest = 0u, adest = 0u;
  for (uint s = 0u; s < ntev; s++) {
    uvec4 st = pu.stage[s];
    uint order = st.z;
    uint tcid = order & 15u, map = (order >> 4) & 15u, ras = (order >> 8) & 7u;
    uint kcs = (order >> 11) & 31u, kas = (order >> 16) & 31u, rsw = (order >> 21) & 3u, tsw = (order >> 23) & 3u;

    vec2 size = map < 8u ? pu.texsize[map].xy : vec2(1.0);
    vec2 tct = vec2(0.0);
    if (tcid < 8u) {
      vec3 t = v_tc[tcid];
      tct = t.xy / (t.z != 0.0 ? t.z : 1.0) * size;
    }
    int bump_alpha = 0;
    uint iw = st.w;
    if (iw != 0u) {
      uint bt = iw & 3u, fmt = (iw >> 2) & 3u, bias = (iw >> 4) & 7u, asel = (iw >> 7) & 3u, mtx = (iw >> 9) & 15u;
      uint ws = (iw >> 13) & 7u, wt = (iw >> 16) & 7u;
      bool addprev = ((iw >> 20) & 1u) != 0u;
      ivec3 v = ind[bt];
      if (asel != 0u) {
        int comp = asel == 1u ? v.x : (asel == 2u ? v.y : v.z);
        bump_alpha = fmt == 1u ? (comp & 0xE0) : (fmt == 2u ? (comp & 0xF0) : (comp & 0xF8));
      }
      int mask = fmt == 0u ? 255 : (fmt == 1u ? 31 : (fmt == 2u ? 15 : 7));
      v &= ivec3(mask);
      int b = fmt == 0u ? -128 : 1;
      if ((bias & 1u) != 0u) v.x += b;
      if ((bias & 2u) != 0u) v.y += b;
      if ((bias & 4u) != 0u) v.z += b;
      vec2 off = vec2(0.0);
      if (mtx >= 1u && mtx <= 3u) {
        ivec4 r0 = pu.ind_mtx[(mtx - 1u) * 2u], r1 = pu.ind_mtx[(mtx - 1u) * 2u + 1u];
        off = vec2(dot(vec3(r0.xyz), vec3(v)), dot(vec3(r1.xyz), vec3(v))) / 1024.0 * exp2(float(r0.w));
      } else if (mtx >= 5u && mtx <= 7u) {  // dynamic S: texcoord * s, scaled like static matrix mtx-5
        off = tct * float(v.x) / 256.0 * exp2(float(pu.ind_mtx[(mtx - 5u) * 2u].w));
      } else if (mtx >= 9u && mtx <= 11u) {  // dynamic T
        off = tct * float(v.y) / 256.0 * exp2(float(pu.ind_mtx[(mtx - 9u) * 2u].w));
      }
      vec2 w = tct;
      if (ws == 6u) w.x = 0.0;
      else if (ws != 0u) w.x = mod(w.x, float(256u >> (ws - 1u)));
      if (wt == 6u) w.y = 0.0;
      else if (wt != 0u) w.y = mod(w.y, float(256u >> (wt - 1u)));
      tevcoord = (addprev ? tevcoord : vec2(0.0)) + w + off;
    } else {
      tevcoord = tct;
    }

    ivec4 texc = ivec4(255);
    if (map < 8u) texc = sample_map(map, tevcoord / size);
    texc = swz(texc, tsw);
    last_tex = texc;
    ivec4 rasc = ivec4(0);
    if (ras == 0u) rasc = c0;
    else if (ras == 1u) rasc = c1;
    else if (ras == 5u) rasc = ivec4(bump_alpha);
    else if (ras == 6u) rasc = ivec4(bump_alpha | (bump_alpha >> 5));
    rasc = swz(rasc, rsw);
    ivec3 kc = konst_c(kcs);
    int ka = konst_a(kas);

    // ---- colour combiner
    uint cw = st.x;
#ifdef METAL
    ivec3 ca = tev_color_input(cw & 15u, r, texc, rasc, kc) & 255;
    ivec3 cb = tev_color_input((cw >> 4) & 15u, r, texc, rasc, kc) & 255;
    ivec3 cc = tev_color_input((cw >> 8) & 15u, r, texc, rasc, kc) & 255;
    ivec3 cd = tev_color_input((cw >> 12) & 15u, r, texc, rasc, kc);
#else
    ivec3 ci[16] = ivec3[16](r[0].rgb, ivec3(r[0].a), r[1].rgb, ivec3(r[1].a), r[2].rgb, ivec3(r[2].a), r[3].rgb,
                             ivec3(r[3].a), texc.rgb, ivec3(texc.a), rasc.rgb, ivec3(rasc.a), ivec3(255), ivec3(128),
                             kc, ivec3(0));
    ivec3 ca = ci[cw & 15u] & 255, cb = ci[(cw >> 4) & 15u] & 255, cc = ci[(cw >> 8) & 15u] & 255;
    ivec3 cd = ci[(cw >> 12) & 15u];
#endif
    uint cbias = (cw >> 16) & 3u, cscale = (cw >> 20) & 3u;
    bool csub = ((cw >> 18) & 1u) != 0u, cclamp = ((cw >> 19) & 1u) != 0u;
    ivec3 cres;
    if (cbias == 3u) {  // comparison modes
      uint op = (cscale << 1) | (csub ? 1u : 0u);
      if (op >= 6u) {
        bvec3 m = op == 6u ? greaterThan(ca, cb) : equal(ca, cb);
        cres = cd + ivec3(m) * cc;
      } else {
        int va = cmp_value(ca, op), vb = cmp_value(cb, op);
        bool pass = (op & 1u) != 0u ? va == vb : va > vb;
        cres = cd + (pass ? cc : ivec3(0));
      }
    } else {
      ivec3 l = ivec3(lerp8(ca.r, cb.r, cc.r), lerp8(ca.g, cb.g, cc.g), lerp8(ca.b, cb.b, cc.b));
      cres = scale3(cd + (csub ? -l : l) + ivec3(bias_of(cbias)), cscale);
    }
    cres = cclamp ? clamp(cres, 0, 255) : clamp(cres, -1024, 1023);

    // ---- alpha combiner
    uint aw = st.y;
#ifdef METAL
    int aa = tev_alpha_input(aw & 7u, r, texc, rasc, ka) & 255;
    int ab = tev_alpha_input((aw >> 3) & 7u, r, texc, rasc, ka) & 255;
    int ac = tev_alpha_input((aw >> 6) & 7u, r, texc, rasc, ka) & 255;
    int ad = tev_alpha_input((aw >> 9) & 7u, r, texc, rasc, ka);
#else
    int ai[8] = int[8](r[0].a, r[1].a, r[2].a, r[3].a, texc.a, rasc.a, ka, 0);
    int aa = ai[aw & 7u] & 255, ab = ai[(aw >> 3) & 7u] & 255, ac = ai[(aw >> 6) & 7u] & 255, ad = ai[(aw >> 9) & 7u];
#endif
    uint abias = (aw >> 16) & 3u, ascale = (aw >> 20) & 3u;
    bool asub = ((aw >> 18) & 1u) != 0u, aclamp = ((aw >> 19) & 1u) != 0u;
    int ares;
    if (abias == 3u) {
      uint op = (ascale << 1) | (asub ? 1u : 0u);
      int va = op >= 6u ? aa : cmp_value(ca, op), vb = op >= 6u ? ab : cmp_value(cb, op);
      bool pass = (op & 1u) != 0u ? va == vb : va > vb;
      ares = ad + (pass ? ac : 0);
    } else {
      int l = lerp8(aa, ab, ac);
      ares = scale_i(ad + (asub ? -l : l) + bias_of(abias), ascale);
    }
    ares = aclamp ? clamp(ares, 0, 255) : clamp(ares, -1024, 1023);

    cdest = (cw >> 22) & 3u;
    adest = (aw >> 22) & 3u;
    r[cdest].rgb = cres;
    r[adest].a = ares;
  }

  // the output is the register the last stage wrote
  ivec4 outc = clamp(ivec4(r[cdest].rgb, r[adest].a), 0, 255);

  // alpha test
  uvec4 at = pu.alpha_test;
  bool t0 = alpha_cmp(at.x, outc.a, int(at.y)), t1 = alpha_cmp(at.w, outc.a, int(pu.pe.w));
  bool pass = at.z == 0u ? (t0 && t1) : (at.z == 1u ? (t0 || t1) : (at.z == 2u ? (t0 != t1) : (t0 == t1)));
#ifdef METAL
  if (kAlphaTest && !pass) discard;
#else
  if (!pass) discard;
#endif

#ifdef ZTEX
  {
    uint op = pu.misc.z & 15u, zfmt = pu.misc.z >> 4;
    float depth = gl_FragCoord.z;
    if (op != 0u) {
      int z;
      if (zfmt == 0x11u) z = last_tex.r;
      else if (zfmt == 0x13u) z = (last_tex.a << 8) | last_tex.r;
      else z = (last_tex.r << 16) | (last_tex.g << 8) | last_tex.b;
      int base = op == 1u ? int(round(gl_FragCoord.z * 16777215.0)) : 0;
      depth = clamp(float(base + z + int(pu.misc.w)) / 16777215.0, 0.0, 1.0);
    }
    gl_FragDepth = depth;
  }
#endif

  // fog
  uint fsel = pu.fog_info.x;
  if (fsel != 0u) {
    float z = gl_FragCoord.z;
    float ze = pu.fog_info.y != 0u ? pu.fog.x * z : pu.fog.x / max(pu.fog.y - z, 1.0e-7);
    if (pu.fog_info.z != 0u) {
      float x = gl_FragCoord.x / max(pu.efb.x, 1.0);
      int idx = min(9, int(abs(x - float(pu.fog_info.w))) >> 5);
      ze *= float(pu.fog_range[idx >> 2][idx & 3]) / 256.0;
    }
    float f = clamp(ze - pu.fog.z, 0.0, 1.0);
    if (fsel == 4u) f = 1.0 - exp2(-8.0 * f);
    else if (fsel == 5u) f = 1.0 - exp2(-8.0 * f * f);
    else if (fsel == 6u) f = exp2(-8.0 * (1.0 - f));
    else if (fsel == 7u) {
      float g = 1.0 - f;
      f = exp2(-8.0 * g * g);
    }
    outc.rgb = ivec3(round(mix(vec3(outc.rgb), pu.fog_color.rgb, f)));
  }

#ifdef DUAL_SRC
  o_color = vec4(vec3(outc.rgb), float(pu.pe.y)) / 255.0;
  o_blend = vec4(float(outc.a) / 255.0);
#else
  o_color = vec4(outc) / 255.0;
#endif
#ifdef METAL
  if (mp.white != 0u) o_color = vec4(1.0);
#endif
}
