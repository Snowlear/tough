/*
 * Tough GPU back end: Metal, the GPU interface macOS itself provides.
 *
 * No SDK headers and no frameworks linked: Metal.framework and QuartzCore are loaded at run time and called
 * through the Objective-C runtime by hand (macos.h). The shaders below are ours, in Metal's shading
 * language, compiled from source by the system when the program starts. If anything is missing, gpu_init
 * returns 0 and the engine keeps using its CPU renderer.
 *
 * The same frame as the Direct3D 11 back end draws: everything into an offscreen texture of the render
 * size (4x multisampled by default), the sun's two shadow cascades into one depth map before it, the sea
 * over a copy of the frame and its depth, the glass blended last; then the texture is stretched to the
 * window's layer and shown.
 *
 * Each frame goes to the GPU as two command buffers queued in order: the uploads (images, meshes, new
 * textures - copied from the CPU by a blit) and the frame itself. Up to three frames are in flight; the
 * data made each frame (quads, instances, pictures) lives in that frame's own buffer until it is done.
 */
#include "macos.h"

#define STR_(x) #x
#define STR(x) STR_(x)

/* ---------------------------------------------------------------- shaders (ours) */
static const char shader_src[] =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "struct Params { float2 inv_size; float2 focal; float near_z; float fog_s; float fog_e; float ambient; float4 fog_color;\n"
    "  float time; float sun; float shadows; float stexel; float4 vi0; float4 vi1; float4 vi2; float4 lightw;\n"
    "  float4 sr[2]; float4 su[2]; float4 sf[2]; float4 sc[2]; float4 sunc; float4 skyz; float4 skyh;\n"
    "  float4 nl; float4 lp[" STR(G3D_LIGHTS) "]; float4 ld[" STR(G3D_LIGHTS) "]; float4 lc[" STR(G3D_LIGHTS) "];\n"
    "  float4 fbank[" STR(G3D_FOG_BANKS) "]; float4 fbramp; float4 fogt; float4 lg; float4 hdr;\n"
    "  float4 amb_up; float4 amb_dn; float4 grd; float4 haze; float4 cloud_eye; float4 cloud_wind; };\n"
    "constexpr sampler pt(filter::nearest, address::clamp_to_edge);\n"
    "constexpr sampler lin2(filter::linear, mip_filter::linear, address::clamp_to_edge);\n"
    "constexpr sampler aniso(filter::linear, mip_filter::linear, address::repeat, max_anisotropy(8));\n"
    "constexpr sampler cmp(filter::linear, address::clamp_to_border, border_color::opaque_white, compare_func::less_equal);\n"
    /* 2D quads: solid, sprite, circle, shadow, lit ball, a picture made on the CPU, tinted masks. The picture
       (gfx_copy, gfx_blit) is read straight from the frame's buffer, pixel by pixel. */
    "struct Q { float x, y, u, v, px, py, pw, ph; uint col, mode; };\n"
    "struct QO { float4 pos [[position]]; float2 uv; float4 p; float4 col; uint mode [[flat]]; };\n"
    "vertex QO vs2d(uint id [[vertex_id]], const device Q *q [[buffer(1)]], constant Params &P [[buffer(0)]]) {\n"
    "  Q v = q[id]; QO o; o.pos = float4(v.x * 2 * P.inv_size.x - 1, 1 - v.y * 2 * P.inv_size.y, 0, 1);\n"
    "  o.uv = float2(v.u, v.v); o.p = float4(v.px, v.py, v.pw, v.ph); o.col = unpack_unorm4x8_to_float(v.col);\n"
    "  o.mode = v.mode; return o; }\n"
    "#define vec2 float2\n#define vec3 float3\n#define vec4 float4\n#define sampler2D texture2d<float>\n"
    "#define NOISE_TEX(t,uv) t.sample(lin2,uv,level(0.0)).rg\n"
#include "cloud_shader.h"
    "#undef vec2\n#undef vec3\n#undef vec4\n#undef sampler2D\n#undef NOISE_TEX\n"
    "fragment float4 ps2d(QO v [[stage_in]], texture2d<float> atlas [[texture(0)]], const device uint *scr [[buffer(1)]],\n"
    "                     constant uint2 &scr_size [[buffer(2)]], constant Params &P [[buffer(0)]]) {\n"
    "  if (v.mode == 1) { float4 t = atlas.sample(pt, v.uv); return float4(t.rgb * t.a, t.a); }\n"
    /* liquid glass (gfx_glass) without a copy of the frame here: a see-through tint, the same rim and shade */
    "  if (v.mode == 9) { float2 p = v.p.xy, hs = v.p.zw; float r = min(v.uv.x, min(hs.x, hs.y));\n"
    "    int f = int(floor(v.uv.y)); float press = saturate((fract(v.uv.y) - 0.05) / 0.85);\n"
    "    float2 q = abs(p) - (hs - r); float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
    "    float cover = saturate(0.5 - d / 1.5); if (cover <= 0) discard_fragment();\n"
    "    float2 n = (q.x > 0 || q.y > 0) ? normalize(max(q, float2(1e-4))) : (q.x > q.y ? float2(1, 0) : float2(0, 1));\n"
    "    n *= float2(p.x < 0 ? -1 : 1, p.y < 0 ? -1 : 1);\n"
    "    float bw = max(0.4 * min(hs.x, hs.y), 1.0), x = saturate(-d / bw), u = 1 - x;\n"
    "    float a = (f & 4) != 0 ? 0.8 : (f & 2) != 0 ? 0.92 : (f & 8) != 0 ? 0.85 : 0.6;\n"
    "    float3 c = (f & 4) != 0 ? float3(0.06, 0.08, 0.13) : mix(float3(0.16, 0.19, 0.27), v.col.rgb, 0.7 * v.col.a);\n"
    "    if ((f & 4) == 0) { float2 L = float2(-0.55, -0.83); float dl = dot(n, L);\n"
    "      float fres = u * u * u * u * 0.5 * (1 + 0.5 * press); c += fres * (max(dl, 0.0) + max(-dl, 0.0) * 0.25 + 0.15);\n"
    "      c = mix(c, float3(1), 0.3 * max(-n.y, 0.0) * (1 - smoothstep(0.0, 1.5, -d)));\n"
    "      c *= 1 - 0.12 * saturate(dot(p / hs, -L) * 0.5 + 0.5); c += 0.25 * press; a = max(a, fres); }\n"
    "    a *= cover; return float4(saturate(c) * a, a); }\n"
    "  if (v.mode == 5) { int2 s = int2(scr_size), q = clamp(int2(floor(v.uv * float2(s))), int2(0), s - 1);\n"
    "    uint c = scr[q.y * s.x + q.x];\n"
    "    return float4(float((c >> 16) & 255u), float((c >> 8) & 255u), float(c & 255u), 255.0) / 255.0; }\n"
    "  if (v.mode == 6) { float a = atlas.sample(pt, v.uv).a * v.col.a; return float4(v.col.rgb * a, a); }\n"
    "  if (v.mode == 7) { float a = atlas.sample(lin2, v.uv).a * v.col.a; return float4(v.col.rgb * a, a); }\n"
    "  if (v.mode == 8) { float2 xy = (v.p.xy * P.inv_size * 2.0 - 1.0) * float2(1.0,-1.0) / P.focal;\n"
    "    float3 d = normalize(float3(xy,1.0)); float3 ray = float3(dot(P.vi0.xyz,d), dot(P.vi1.xyz,d), dot(P.vi2.xyz,d));\n"
    "    float j = fract(52.982 * fract(dot(v.p.xy, float2(0.06711056,0.00583715))));\n"
    "    return cloudDeck(atlas,float4(v.uv,v.p.zw),ray,v.col,P.cloud_eye,P.cloud_wind,P.time,P.lightw.xyz,P.sunc.rgb,P.skyh.rgb,j); }\n"
    "  if (v.mode >= 2) {\n"
    "    float2 q = v.p.xy / v.p.zw;\n"
    "    if (dot(q, q) > 1.0) { discard_fragment(); return float4(0.0); }\n"
    "    if (v.mode == 3) return float4(0, 0, 0, v.col.a);\n"
    "    if (v.mode == 4) {\n"
    "      float r = v.p.z, dx = v.p.x, dy = v.p.y, r2 = r * r;\n"
    "      float ex = dx + r * 0.4, ey = dy + r * 0.4, d = ex * ex + ey * ey;\n"
    "      float k = 270.0 - d * 230.0 / (r2 * 3.0);\n"
    "      k = max(k * (1024.0 - (dx * dx + dy * dy) * 380.0 / r2) / 1024.0, 28.0);\n"
    "      float3 c = floor(v.col.rgb * 255.0 + 0.5) * k / 256.0;\n"
    "      float spec = r2 / 14.0 + 1.0;\n"
    "      if (d < spec) c += (spec - d) * 230.0 / spec;\n"
    "      return float4(saturate(c / 255.0), 1);\n"
    "    }\n"
    "  }\n"
    "  return float4(v.col.rgb, 1);\n"
    "}\n"
    /* 3D meshes: per-instance model->view rows, Gouraud light, fog per pixel, reversed depth, optional
       texture (mipmapped, anisotropic) whose coordinates follow the instance scale; an atlas texture's tile
       repeats inside the tile the vertex names. Vertices and instances are read from their buffers. */
    "struct MVtx { packed_float3 pos; packed_float3 nrm; uint col; float u, v; uint ax; };\n"
    "struct Inst { float4 r0, r1, r2, lt, tint, scl, wd; };\n"
    "struct MO { float4 pos [[position]]; float3 base; float fog; float2 uv; float tex [[flat]]; float4 rect [[flat]];\n"
    "  float3 vpos; float3 wpos; float3 wn; float2 wave; float mat [[flat]]; float3 diffc; float3 ls0; float3 ls1;\n"
    "  float3 vn; float3 alb; uint lmask [[flat]]; };\n"
    /* the sun's view in two cascades side by side in one depth map */
    "float3 to_light(constant Params &P, float3 vp, int c) {\n"
    "  float3 w = float3(dot(P.vi0.xyz, vp), dot(P.vi1.xyz, vp), dot(P.vi2.xyz, vp)) - P.sc[c].xyz;\n"
    "  return float3(dot(P.sr[c].xyz, w), dot(P.su[c].xyz, w), dot(P.sf[c].xyz, w)); }\n"
    "float shadow_at(constant Params &P, depth2d<float> sm, float3 l, float c) {\n"
    "  float2 uv = float2(l.x * 0.5 + 0.5, 0.5 - l.y * 0.5); float d = l.z * 0.5 + 0.5;\n"
    "  if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || d > 1.0) return 1.0;\n"
    "  float2 t = float2((uv.x + c) * 0.5, uv.y), k = float2(P.stexel * 0.5, P.stexel); float s = 0.0;\n"
    "  for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++)\n"
    "    s += sm.sample_compare(cmp, t + float2(float(i), float(j)) * k, d - 0.0005);\n"
    "  return s / 9.0; }\n"
    /* water: six trains of waves heading for the shore, summed in the vertex shader */
    "constant float4 WD[6] = { float4(-0.16, -0.99, 27, 0.15), float4(0.38, -0.92, 16, 0.085),\n"
    "  float4(-0.58, -0.81, 9.5, 0.05), float4(0.12, -0.99, 5.8, 0.026), float4(0.83, -0.56, 3.6, 0.013),\n"
    "  float4(-0.9, -0.44, 2.3, 0.007) };\n"
    "float3 waves(float2 p, float t) { float h = 0.0, gx = 0.0, gz = 0.0;\n"
    "  for (int i = 0; i < 6; i++) { float k = 6.2831853 / WD[i].z, w = sqrt(9.81 * k);\n"
    "    float c; float s = sincos(k * dot(WD[i].xy, p) - w * t + float(i) * 1.7, c);\n"
    "    h += WD[i].w * s; gx += WD[i].w * k * WD[i].x * c; gz += WD[i].w * k * WD[i].y * c; }\n"
    "  return float3(h, gx, gz); }\n"
    "float hash2(float2 p) { return fract(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise2(float2 p) { float2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash2(i), hash2(i + float2(1, 0)), f.x), mix(hash2(i + float2(0, 1)), hash2(i + 1.0), f.x), f.y); }\n"
    "struct SO { float4 pos [[position]]; };\n"
    "SO shadow_pos(constant Params &P, MVtx m, Inst it, int c) { float4 p = float4(float3(m.pos), 1.0);\n"
    "  float3 vp = float3(dot(it.r0, p), dot(it.r1, p), dot(it.r2, p));\n"
    "  float3 l = to_light(P, vp, c); SO o; o.pos = float4(l.x, l.y, l.z * 0.5 + 0.5, 1.0); return o; }\n"
    "vertex SO vsshadow0(uint id [[vertex_id]], uint ii [[instance_id]], const device MVtx *vb [[buffer(1)]],\n"
    "  const device Inst *ib [[buffer(2)]], constant Params &P [[buffer(0)]]) { return shadow_pos(P, vb[id], ib[ii], 0); }\n"
    "vertex SO vsshadow1(uint id [[vertex_id]], uint ii [[instance_id]], const device MVtx *vb [[buffer(1)]],\n"
    "  const device Inst *ib [[buffer(2)]], constant Params &P [[buffer(0)]]) { return shadow_pos(P, vb[id], ib[ii], 1); }\n"
    "vertex MO vs3d(uint id [[vertex_id]], uint ii [[instance_id]], const device MVtx *vb [[buffer(1)]],\n"
    "  const device Inst *ib [[buffer(2)]], constant Params &P [[buffer(0)]]) {\n"
    "  MVtx m = vb[id]; Inst it = ib[ii]; MO o;\n"
    "  float3 mpos = float3(m.pos), nrm = float3(m.nrm); float2 muv = float2(m.u, m.v);\n"
    "  float3 pos = mpos, wn = float3(0, 1, 0);\n"
    "  o.wpos = mpos + it.wd.xyz; o.wave = float2(0.0); o.mat = it.wd.w;\n"
    "  if (it.wd.w > 0.5 && it.wd.w < 1.5) { float3 w = waves(o.wpos.xz, P.time) * muv.x;\n"
    "    pos.y += w.x; o.wpos.y += w.x; wn = normalize(float3(-w.y, 1.0, -w.z)); o.wave = float2(w.x / 0.3, muv.y); }\n"
    "  float4 p = float4(pos, 1.0);\n"
    "  float3 vp = float3(dot(it.r0, p), dot(it.r1, p), dot(it.r2, p));\n"
    "  o.pos = float4(vp.x * P.focal.x, vp.y * P.focal.y, P.near_z, vp.z);\n"
    "  if (it.wd.w > 2.5) wn = normalize(float3(dot(it.r0.xyz, nrm), dot(it.r1.xyz, nrm), dot(it.r2.xyz, nrm)));\n"
    "  o.vpos = vp; o.wn = wn; o.ls0 = to_light(P, vp, 0); o.ls1 = to_light(P, vp, 1);\n"
    "  float3 col = unpack_unorm4x8_to_float(m.col).rgb * it.tint.rgb;\n"
    "  float dl = max(dot(nrm, it.lt.xyz), 0.0) * (256.0 - P.ambient) * P.sun;\n"
    "  bool unlit = it.wd.w > 0.5 && it.wd.w < 2.5;\n"
    "  float3 vn = float3(dot(it.r0.xyz, nrm), dot(it.r1.xyz, nrm), dot(it.r2.xyz, nrm));\n"
    "  o.vn = vn * rsqrt(max(dot(vn, vn), 1e-8)); o.alb = unlit ? float3(0.0) : col;\n"
    /* the ambient by the way it faces: the sky's from above, the ground's from below (g3d_ambient_sky) */
    "  float3 hemi = mix(P.amb_dn.rgb, P.amb_up.rgb, saturate(dot(P.vi1.xyz, o.vn) * 0.5 + 0.5));\n"
    "  o.base = unlit ? col : col * hemi * P.ambient / 256.0; o.diffc = unlit ? float3(0.0) : col * dl * P.sunc.rgb / 256.0;\n"
    "  o.lmask = uint(it.tint.w);\n"
    "  o.fog = vp.z;\n"
    "  float4 s = float4(it.scl.xyz, 1.0);\n"
    "  o.uv = float2(muv.x * s[m.ax & 3u], muv.y * s[(m.ax >> 2) & 3u]);\n"
    "  o.tex = (it.lt.w > 0.5 && (m.ax & 16u) == 0u) ? 1.0 : 0.0;\n"
    "  uint tx = uint(max(it.lt.w, 1.0)), ty = uint(max(it.scl.w, 1.0)), t = (m.ax >> 8) & 255u;\n"
    "  o.rect = float4(float(t % tx) / float(tx), float(t / tx % ty) / float(ty), 1.0 / float(tx), 1.0 / float(ty));\n"
    "  return o; }\n"
    /* a ray from the water through the frame drawn so far (view space), until it is just behind what the
       depth there holds; fading towards the screen's edges */
    "float4 trace(constant Params &P, texture2d<float> scene, texture2d<float> sdepth, float3 Pv, float3 R) {\n"
    "  float3 Q = Pv; float st = max(0.2, Pv.z * 0.015);\n"
    "  for (int i = 0; i < 44; i++) { Q += R * st; st *= 1.11;\n"
    "    if (Q.z < P.near_z * 4.0) break;\n"
    "    float2 nd = float2(Q.x * P.focal.x, Q.y * P.focal.y) / Q.z;\n"
    "    if (abs(nd.x) > 1.0 || abs(nd.y) > 1.0) break;\n"
    "    float2 uv = float2(nd.x * 0.5 + 0.5, 0.5 - nd.y * 0.5);\n"
    "    float d = sdepth.sample(pt, uv, level(0)).r; if (d <= 0.0) continue;\n"
    "    float zs = P.near_z / d;\n"
    "    if (Q.z > zs && Q.z < zs + st * 2.5 + 1.0) {\n"
    "      float3 A = Q - R * st, B = Q;\n"
    "      for (int j = 0; j < 6; j++) { float3 Mq = (A + B) * 0.5; float2 n2 = float2(Mq.x * P.focal.x, Mq.y * P.focal.y) / Mq.z;\n"
    "        float2 u2 = float2(n2.x * 0.5 + 0.5, 0.5 - n2.y * 0.5); float z2 = P.near_z / max(sdepth.sample(pt, u2, level(0)).r, 1e-9);\n"
    "        if (Mq.z > z2) B = Mq; else A = Mq; uv = u2; nd = n2; }\n"
    "      float2 e = saturate((1.0 - abs(nd)) * 5.0);\n"
    "      return float4(scene.sample(aniso, uv, level(0)).rgb, e.x * e.y * saturate(1.3 - float(i) / 44.0)); } }\n"
    "  return float4(0.0); }\n"
    "float3 sky_at(constant Params &P, float3 r) {\n"
    "  return r.y < 0.0 ? P.skyh.rgb * 0.8 : mix(P.skyh.rgb, P.skyz.rgb, pow(saturate(r.y), 0.45)); }\n"
    /* the sea: the water's own colour and the sand under the shallows, the sky mirrored (Fresnel), the sun's
       glitter (a Beckmann spread of slopes), foam; in a shadow it keeps the sky but loses the sun */
    "float3 water(constant Params &P, MO v, float sh, texture2d<float> scene, texture2d<float> sdepth) {\n"
    "  float t = P.time; float2 p = v.wpos.xz, g = float2(0.0);\n"
    "  for (int i = 0; i < 4; i++) { float a = float(i) * 2.39996 + 0.6, k = 6.2831853 / (1.1 + float(i) * 0.63);\n"
    "    float2 d = float2(cos(a), sin(a)); g += d * cos(k * dot(d, p) - sqrt(9.81 * k) * t + float(i) * 3.1) * k * 0.0036; }\n"
    "  float nearw = saturate(1.0 - v.vpos.z / 220.0); g *= nearw * nearw;\n"
    "  float3 nw = normalize(v.wn + float3(-g.x, 0.0, -g.y));\n"
    "  float3 Vv = normalize(-v.vpos), Vw = normalize(float3(dot(P.vi0.xyz, Vv), dot(P.vi1.xyz, Vv), dot(P.vi2.xyz, Vv)));\n"
    "  float3 Lw = normalize(P.lightw.xyz), Rw = reflect(-Vw, nw);\n"
    "  float day = saturate(P.ambient / 190.0 + P.sun * 0.25), amb = P.ambient / 256.0;\n"
    "  float3 E = P.sunc.rgb * P.sun * saturate(Lw.y) * (1.0 - amb) * 1.4 * sh + mix(float3(1.0), P.skyz.rgb * 1.6, 0.35) * amb;\n"
    "  float depth = max(v.wave.y, 0.0);\n"
    "  float3 T = exp(-float3(0.42, 0.1, 0.12) * depth * 2.2);\n"
    "  float3 body = (float3(0.02, 0.066, 0.08) * (1.0 - T) + float3(0.8, 0.74, 0.58) * T) * E;\n"
    "  float nv = saturate(dot(nw, Vw)), F = 0.02 + 0.98 * pow(1.0 - nv, 5.0);\n"
    "  float3 nr = normalize(mix(float3(0, 1, 0), nw, 0.55));\n"
    "  float3 Rr = reflect(-Vw, nr), Rv = Rr.x * P.vi0.xyz + Rr.y * P.vi1.xyz + Rr.z * P.vi2.xyz;\n"
    "  float4 h = Rr.y > -0.05 ? trace(P, scene, sdepth, v.vpos, normalize(Rv)) : float4(0.0);\n"
    "  float3 refl = mix(sky_at(P, Rw) * day, h.rgb, h.a);\n"
    "  float3 c = body * (1.0 - F) + refl * F;\n"
    "  float3 H = normalize(Lw + Vw); float nh = max(dot(nw, H), 1e-3), c2 = nh * nh;\n"
    "  float m2 = clamp(0.012 + v.vpos.z * 0.00008, 0.012, 0.075);\n"
    "  float D = exp(-(1.0 - c2) / (c2 * m2)) / (3.14159 * m2 * c2 * c2);\n"
    "  float Fh = 0.02 + 0.98 * pow(1.0 - saturate(dot(H, Vw)), 5.0);\n"
    "  c += P.sunc.rgb * P.sun * step(0.0, Lw.y) * D * Fh / (4.0 * max(nv, 0.08)) * 1.6 * sh;\n"
    "  c = select(0.8 + 0.2 * (1.0 - exp(-(c - 0.8) * 5.0)), c, c < 0.8);\n"
    "  float diff = amb + saturate(dot(nw, Lw)) * (1.0 - amb) * P.sun * (0.35 + 0.65 * sh);\n"
    "  float nz = vnoise2(p * 0.35 + float2(t * 0.05, 0.0)) * 0.6 + vnoise2(p * 1.3) * 0.4;\n"
    "  float band = fract(depth * 0.9 + t * 0.16 + nz * 0.25);\n"
    "  float lines = saturate(1.0 - abs(band - 0.88) / 0.07) * saturate(1.0 - depth / 2.4) * smoothstep(0.3, 0.6, nz);\n"
    "  float swash = saturate(1.0 - depth / 0.4) * smoothstep(0.25, 0.55, vnoise2(p * 2.0 + t * 0.3));\n"
    "  float caps = smoothstep(0.8, 1.0, v.wave.x) * smoothstep(0.6, 0.85, vnoise2(p * 0.6 + t * 0.12)) * saturate(depth / 3.0 - 1.0) * nearw * nearw;\n"
    "  float foam = saturate(lines + swash + caps * 0.8);\n"
    "  return mix(c, float3(0.9, 0.93, 0.95) * (0.3 + 0.7 * diff) * day, foam * 0.9); }\n"
    /* the frame's own lights (headlamps, lamps): spots and points, fading out to their reach */
    "float3 own_lights(constant Params &P, float3 Pp, float3 n, uint m) { float3 s = float3(0.0); int cnt = int(P.nl.x);\n"
    "  if (dot(Pp, Pp) > P.nl.y * P.nl.y) return s;\n"
    "  for (int i = 0; i < cnt; i++) { if (m == 0u) break; uint bit = m & 1u; m = m >> 1; if (bit == 0u) continue;\n"
    "    float3 d = P.lp[i].xyz - Pp; float dd = dot(d, d), r = P.lp[i].w;\n"
    "    if (dd > r * r) continue;\n"
    "    float dist = sqrt(dd); float3 L = d / max(dist, 0.001); float att = 1.0 - dist / r; att *= att;\n"
    "    float spot = P.ld[i].w < -1.5 ? 1.0 : smoothstep(P.ld[i].w, P.lc[i].w, dot(-L, P.ld[i].xyz));\n"
    "    s += P.lc[i].rgb * att * spot * saturate(dot(n, L) * 0.5 + 0.5); }\n"
    "  return s; }\n"
    /* What a shining surface mirrors, by the way the mirrored ray goes (world): the sky from the horizon up,
       the road and its dusk below, between them a town's roofline (dark blocks, lit windows at night); in a
       studio (P.skyz.w) a dark room with long strips of light overhead. */
    "float hash1(float x) { return fract(sin(x * 91.7) * 43758.5); }\n"
    "float3 env_at(constant Params &P, float3 r, float rough) { float day = clamp(P.ambient / 190.0 + P.sun * 0.25, 0.0, 1.0);\n"
    "  if (P.skyz.w > 0.5) { float a = atan2(r.x, r.z);\n"
    "    float strips = smoothstep(0.50 - rough, 0.56 + rough, r.y) * (1.0 - smoothstep(0.90 - rough, 0.96 + rough, r.y)) * smoothstep(0.25, 0.4 + rough, abs(sin(a * 1.5 + 0.6)));\n"
    "    float box = smoothstep(0.10 - rough, 0.14 + rough, r.y) * (1.0 - smoothstep(0.30 - rough, 0.36 + rough, r.y)) * smoothstep(0.55, 0.7 + rough, sin(a * 2.0 + 1.1));\n"
    "    float3 room = mix(float3(0.015, 0.017, 0.02), float3(0.07, 0.08, 0.095), smoothstep(-0.3, 0.6, r.y));\n"
    "    float3 flr = float3(0.05, 0.055, 0.062) * smoothstep(-0.9, 0.0, r.y);\n"
    "    return (r.y < 0.0 ? flr : room) + float3(1.0, 0.98, 0.95) * (strips * 1.65 + box * 1.1); }\n"
    "  float3 sk = mix(P.skyh.rgb, P.skyz.rgb, pow(clamp(r.y, 0.0, 1.0), 0.45));\n"
    "  float3 gnd = (float3(0.10, 0.10, 0.105) + P.fog_color.rgb * 0.10) * (0.25 + 0.75 * day);\n"
    "  float a = atan2(r.x, r.z) * 9.0, cell = floor(a), top = 0.03 + 0.12 * hash1(cell) * step(0.25, hash1(cell + 7.0));\n"
    "  float town = (1.0 - smoothstep(top - 0.01 - rough, top + 0.01 + rough, r.y)) * step(0.0, r.y);\n"
    "  float3 wall = (float3(0.16, 0.15, 0.14) + P.fog_color.rgb * 0.25) * (0.2 + 0.8 * day);\n"
    "  float win = step(0.72, hash1(cell * 3.1 + floor(r.y * 90.0))) * step(0.3, fract(a)) * step(fract(a), 0.8) * (1.0 - day) * (1.0 - rough * 4.0);\n"
    "  wall += float3(1.0, 0.78, 0.45) * max(win, 0.0) * 0.9;\n"
    "  float3 c = mix(sk, wall, town * 0.85);\n"
    "  c += P.sunc.rgb * P.sun * pow(clamp(dot(r, P.lightw.xyz * rsqrt(max(dot(P.lightw.xyz, P.lightw.xyz), 1e-6))), 0.0, 1.0), 24.0) * 0.25;\n"
    "  return mix(gnd, c, smoothstep(-0.02 - rough, 0.02 + rough, r.y)); }\n"
    /* the frame's lights glancing off it: a lamp's glint on the paint as the car passes under */
    "float3 own_glints(constant Params &P, float3 pos, float3 n, float3 Vd, uint m, float pw) { float3 s = float3(0.0); int cnt = int(P.nl.x);\n"
    "  if (dot(pos, pos) > P.nl.y * P.nl.y) return s;\n"
    "  for (int i = 0; i < cnt; i++) { if (m == 0u) break; uint bit = m & 1u; m = m >> 1u; if (bit == 0u) continue;\n"
    "    float3 d = P.lp[i].xyz - pos; float dd = dot(d, d), r = P.lp[i].w;\n"
    "    if (dd > r * r) continue;\n"
    "    float dist = sqrt(dd); float3 L = d / max(dist, 0.001); float att = 1.0 - dist / r;\n"
    "    float spot = P.ld[i].w < -1.5 ? 1.0 : smoothstep(P.ld[i].w, P.lc[i].w, dot(-L, P.ld[i].xyz));\n"
    "    s += P.lc[i].rgb * att * att * spot * pow(clamp(dot(n, normalize(L + Vd)), 0.0, 1.0), pw); }\n"
    "  return s; }\n"
    /* the grade, as a film's (g3d_grade): greyer by grd.y, an S through the mid-tones by grd.x, the light warmed
       and the shade cooled by grd.z (cooler all through below 0) */
    "float3 graded(constant Params &P, float3 c) { if (P.grd.w < 0.5) return c;\n"
    "  if (P.grd.z < 0.0) { float peak = max(c.r, max(c.g,c.b)); float excess = max(0.0, peak-0.72);\n"
    "    c *= 1.0 - clamp(-P.grd.z*1.67,0.0,1.0) * excess*excess / ((0.28+excess)*max(peak,0.001)); }\n"
    "  float l = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
    "  float3 g = mix(float3(l), c, P.grd.y), q = saturate(g), over = max(g - 1.0, float3(0.0));\n"
    "  g = mix(q, q * q * (3.0 - 2.0 * q), P.grd.x) + over;\n"
    "  float hi = smoothstep(0.12, 0.8, l), w = P.grd.z;\n"
    "  return g * mix(float3(1.0 - 0.02 * w, 1.0 - 0.004 * w, 1.0 + 0.03 * w), float3(1.0 + 0.05 * w, 1.0 + 0.012 * w, 1.0 - 0.06 * w), w > 0.0 ? hi : 1.0); }\n"
    "fragment float4 ps3d(MO v [[stage_in]], constant Params &P [[buffer(0)]], texture2d<float> meshtex [[texture(2)]],\n"
    "  depth2d<float> shadowmap [[texture(3)]], texture2d<float> scene [[texture(4)]], texture2d<float> sdepth [[texture(5)]],\n"
    "  texture2d<float> detailtex [[texture(8)]]) {\n"
    "  float sh = 1.0, sheen = 0.0;\n"
    "  if (P.shadows > 0.5 && (v.mat < 1.5 || v.mat > 2.5))\n"
    "    sh = abs(v.ls0.x) < 0.96 && abs(v.ls0.y) < 0.96 ? shadow_at(P, shadowmap, v.ls0, 0.0) : shadow_at(P, shadowmap, v.ls1, 1.0);\n"
    "  float3 c = v.base + v.diffc * sh;\n"
    "  if (P.nl.x > 0.5 && (v.mat < 0.5 || v.mat > 2.5)) c += v.alb * own_lights(P, v.vpos, normalize(v.vn), v.lmask);\n"
    "  float2 gx = dfdx(v.uv), gy = dfdy(v.uv);\n"
    "  if (v.mat > 0.5 && v.mat < 1.5) c = water(P, v, sh, scene, sdepth);\n"
    "  else {\n"
    "  if (v.mat > 1.5 && v.mat < 2.5) c = v.base;\n"   /* emissive: its own colour, through its texture if it has one */
    "  if (v.tex > 0.5) {\n"
    "    float2 uv = v.uv;\n"
    "    if (v.rect.z < 1.0 || v.rect.w < 1.0) {\n"
    "      gx *= v.rect.zw; gy *= v.rect.zw;\n"
    "      float m = max(length(gx), length(gy)), lim = min(v.rect.z, v.rect.w) / 8.0;\n"
    "      if (m > lim) { gx *= lim / m; gy *= lim / m; }\n"
    /* a tile repeats inside the atlas: the filter is kept from reaching over its edge into the next tile */
    "      float2 ts = float2(float(meshtex.get_width()), float(meshtex.get_height()));\n"
    "      float2 h = max(0.5 / ts, 0.5 * max(abs(gx), abs(gy)));\n"
    "      h = min(h, v.rect.zw * 0.25);\n"
    "      uv = v.rect.xy + clamp(fract(v.uv) * v.rect.zw, h, v.rect.zw - h);\n"
    "    }\n"
    "    float4 tx = meshtex.sample(aniso, uv, gradient2d(gx, gy));\n"
    "    c *= tx.rgb; if (v.mat < 0.5 && P.haze.z > 0.5) sheen = 1.0 - tx.a;\n"
    /* the grain near the eye, where the world puts it: the ground's (red) on what faces up, a wall's (green)
       along a wall; a coarser copy across it; faded out with distance, and off glass */
    "    if (P.amb_dn.w > 0.0 && v.mat < 0.5) {\n"
    "      float3 n = normalize(v.vn), nw = float3(dot(P.vi0.xyz, n), dot(P.vi1.xyz, n), dot(P.vi2.xyz, n));\n"
    "      float wall = abs(nw.y) > 0.7 ? 0.0 : 1.0; float2 hd = nw.xz * rsqrt(max(dot(nw.xz, nw.xz), 1e-6));\n"
    "      float2 q = mix(v.wpos.xz, float2(dot(v.wpos.xz, float2(-hd.y, hd.x)), v.wpos.y), wall) / P.amb_dn.w;\n"
    "      float2 qx = dfdx(q), qy = dfdy(q), q2 = q * 0.229 + 0.31;\n"
    "      float2 d1 = detailtex.sample(aniso, q, gradient2d(qx, qy)).rg, d2 = detailtex.sample(aniso, q2, gradient2d(qx * 0.229, qy * 0.229)).rg;\n"
    "      float g = mix(d1.x, d1.y, wall) - 0.5 + (mix(d2.x, d2.y, wall) - 0.5) * 0.6;\n"
    "      c *= 1.0 + g * mix(0.6, 0.34, wall) * (1.0 - smoothstep(5.0, 45.0, v.vpos.z)) * (1.0 - sheen); }\n"
    "  }}\n"
    /* a texel's sheen (its alpha below one): the sky mirrored as Fresnel's law gives, sharper the stronger; the
       sun's glint. Wet ground: darker, and mirrors in pools where the noise dips (g3d_wet). */
    "  if (v.mat < 0.5 && (sheen > 0.003 || P.amb_up.w > 0.0)) {\n"
    "    float3 n = normalize(v.vn), Vd = normalize(-v.vpos);\n"
    "    if (P.amb_up.w > 0.0 && dot(P.vi1.xyz, n) > 0.6) {\n"
    "      float pn = vnoise2(v.wpos.xz * 0.21) * 0.65 + vnoise2(v.wpos.xz * 0.83 + 7.0) * 0.35;\n"
    "      float wk = P.amb_up.w * (0.3 + 0.7 * smoothstep(0.62 - 0.22 * P.amb_up.w, 0.7 - 0.2 * P.amb_up.w, 1.0 - pn));\n"
    "      c *= 1.0 - 0.35 * wk; sheen = max(sheen, wk * 0.92); }\n"
    "    if (sheen > 0.003) {\n"
    "      float3 V0 = float3(P.vi0.x, P.vi1.x, P.vi2.x), V1 = float3(P.vi0.y, P.vi1.y, P.vi2.y), V2 = float3(P.vi0.z, P.vi1.z, P.vi2.z);\n"
    "      float3 L = normalize(float3(dot(V0, P.lightw.xyz), dot(V1, P.lightw.xyz), dot(V2, P.lightw.xyz)));\n"
    "      float nv = saturate(dot(n, Vd)), R = sheen * (0.08 + 0.92 * pow(1.0 - nv, 4.0));\n"
    "      float3 Rv = reflect(-Vd, n), Rw = float3(dot(P.vi0.xyz, Rv), dot(P.vi1.xyz, Rv), dot(P.vi2.xyz, Rv));\n"
    "      float nh = saturate(dot(n, normalize(L + Vd))), day = saturate(P.ambient / 190.0 + P.sun * 0.25);\n"
    "      c = c * (1.0 - R) + sky_at(P, Rw) * day * R;\n"
    "      c += P.sunc.rgb * pow(nh, mix(40.0, 900.0, sheen * sheen)) * sheen * mix(0.25, 3.0, sheen) * P.sun * sh; } }\n"
    "  float alpha = 1.0;\n"
    "  if (v.mat > 2.5 && v.mat < 6.5) {\n"                           /* what shines: the same few vectors for every kind */
    "    float3 n = normalize(v.vn), Vd = normalize(-v.vpos), L = normalize(P.vi0.xyz * P.lightw.x + P.vi1.xyz * P.lightw.y + P.vi2.xyz * P.lightw.z);\n"
    "    if (v.mat > 3.5 && v.mat < 4.5 && dot(n, Vd) < 0.0) n = -n;\n"
    "    float nh = clamp(dot(n, normalize(L + Vd)), 0.0, 1.0), nv = clamp(dot(n, Vd), 0.0, 1.0);\n"
    "    float3 Rv = reflect(-Vd, n), Rw = float3(dot(P.vi0.xyz, Rv), dot(P.vi1.xyz, Rv), dot(P.vi2.xyz, Rv));\n"
    "    float F = 0.045 + 0.955 * pow(1.0 - nv, 5.0);\n"
    "    float3 glint = own_glints(P, v.vpos, n, Vd, v.lmask, v.mat > 3.5 && v.mat < 4.5 ? 180.0 : 70.0);\n"
    "    if (v.mat < 3.5) {\n"                         /* gloss: solid paint under a clear coat, chrome, plastics */
    "      float lum = dot(v.alb, float3(0.3, 0.59, 0.11)), k = 0.35 + 0.65 * smoothstep(0.02, 0.2, lum);\n"   /* black plastic mirrors less */
    "      c = c * (1.0 - F * 0.6) + env_at(P, Rw, 0.03) * (F * 0.9 + 0.05) * k;\n"
    "      c += P.sunc.rgb * (pow(nh, 220.0) * 1.6 + pow(nh, 30.0) * 0.12) * P.sun * sh * k + glint * 0.5 * k;\n"
    "    } else if (v.mat < 4.5) {\n"                  /* glass: what is behind shows through its tint; the world mirrored
                                                        as Fresnel's law gives, the sun's sharp glint; premultiplied */
    "      float dk = clamp((0.28 - dot(v.alb, float3(0.3, 0.59, 0.11))) * 4.0, 0.0, 1.0);\n"
    "      alpha = min(0.34 + 0.55 * dk + 0.6 * F, 0.97);\n"
    "      c = c * (0.34 + 0.55 * dk) + env_at(P, Rw, 0.0) * (0.06 + 0.9 * F) + P.sunc.rgb * pow(nh, 600.0) * 4.0 * P.sun * sh + glint * 0.8;\n"
    "    } else {\n"                  /* metallic and pearl paint: flakes under a clear coat */
    "      float3 e0 = env_at(P, Rw, 0.0), e1 = env_at(P, Rw, 0.12);\n"
    "      c = c * (0.62 + 0.45 * nv) + v.alb * e1 * (0.35 + 0.35 * nv);\n"   /* the flakes: the world, coloured and blurred */
    "      c = c * (1.0 - F * 0.7) + e0 * (F + 0.06);\n"                   /* the coat: the world, sharp */
    "      c += P.sunc.rgb * (pow(nh, 400.0) * 2.2 + pow(nh, 22.0) * 0.4 * v.alb + pow(nh, 6.0) * 0.06) * P.sun * sh + glint * (0.5 + v.alb);\n"
    "      if (v.mat > 5.5) c += pow(1.0 - nv, 2.2) * float3(0.05, 0.03, 0.085) * (0.35 + 0.65 * P.sun);\n"   /* pearl: violet at the edges */
    "    }\n"
    "  }\n"
    "  if (v.mat > 7.5) { c = float3(0.0); alpha = v.alb.r; }\n"       /* contact shadow */
    "  else if (v.mat > 6.5) { c = v.alb; alpha = 0.0; }\n"            /* additive glow */
    "  else c = graded(P, c);\n"
    "  float bank = 0.0;\n"                          /* the fog banks: how deep in one, thin near the eye */
    "  for (int b = 0; b < " STR(G3D_FOG_BANKS) "; b++) { float4 r = P.fbank[b];\n"
    "    bank = max(bank, min(min(v.wpos.x - r.x, r.z - v.wpos.x), min(v.wpos.z - r.y, r.w - v.wpos.z))); }\n"
    "  bank = saturate(bank / P.fbramp.x) * saturate((v.fog - 60.0) / 160.0);\n"
    "  float air = P.haze.x > 0.0 ? min(1.0 - exp(-max(v.fog, 0.0) * P.haze.x), P.haze.y) : 0.0;\n"   /* the air between (g3d_haze) */
    "  return float4(mix(c, P.fog_color.rgb * alpha, max(max(saturate((v.fog - P.fog_s) / (P.fog_e - P.fog_s)), air), bank)), alpha); }\n"
    /* full-screen passes: the frame stretched to the window, the depth cleared, the frame copied for the sea */
    "struct BO { float4 pos [[position]]; float2 uv; };\n"
    "vertex BO vsblit(uint id [[vertex_id]]) { BO o; float2 uv = float2(float((id << 1) & 2u), float(id & 2u)); o.uv = uv;\n"
    "  o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
    "fragment float4 psblit(BO v [[stage_in]], texture2d<float> src [[texture(0)]], constant uint &smooth [[buffer(0)]]) {\n"
    "  return float4((smooth != 0u ? src.sample(lin2, v.uv) : src.sample(pt, v.uv)).rgb, 1.0); }\n"
    "fragment float4 psnone(BO v [[stage_in]]) { return float4(0.0); }\n"
    /* the frame so far for the sea to read: its colour resolved, its depth made plain (the nearest of the
       samples: depth is reversed) */
    "struct CopyOut { float depth [[color(0)]]; float4 col [[color(1)]]; };\n"
    "fragment CopyOut pscopy_ms(BO v [[stage_in]], depth2d_ms<float> d [[texture(6)]], texture2d_ms<float> c [[texture(7)]]) {\n"
    "  uint2 p = uint2(v.pos.xy); uint n = d.get_num_samples(); CopyOut o; o.depth = 0.0; o.col = float4(0.0);\n"
    "  for (uint i = 0; i < n; i++) { o.depth = max(o.depth, d.read(p, i)); o.col += c.read(p, i); }\n"
    "  o.col /= float(n); return o; }\n"
    "fragment CopyOut pscopy(BO v [[stage_in]], depth2d<float> d [[texture(6)]], texture2d<float> c [[texture(7)]]) {\n"
    "  uint2 p = uint2(v.pos.xy); CopyOut o; o.depth = d.read(p); o.col = c.read(p); return o; }\n";

/* ---------------------------------------------------------------- Metal's numbers */
enum { PF_R32F = 55, PF_BGRA8 = 80, PF_D32F = 252 };
enum { TU_READ = 1, TU_TARGET = 4 };
enum { LOAD_DONTCARE = 0, LOAD_LOAD = 1, LOAD_CLEAR = 2 };
enum { STORE_DONTCARE = 0, STORE_STORE = 1, STORE_RESOLVE_TOO = 3 };
enum { CMP_LESS = 1, CMP_GREATER = 4, CMP_ALWAYS = 7 };
enum { CULL_NONE = 0, CULL_BACK = 2 };
typedef struct { u64 x, y, z; } MtlSize;             /* MTLSize, MTLOrigin */
typedef struct { f64 x, y, w, h, znear, zfar; } MtlViewport;
typedef struct { f64 r, g, b, a; } MtlClear;

/* ---------------------------------------------------------------- state */
int tough_gpu, tough_gpu_ready;
const char *tough_gpu_name = "CPU";
int tough_msaa = 4;
int tough_shadow_size = 2048;
int tough_wireframe, gpu_draw_calls;
int tough_gpu_profile;
f32 tough_gpu_ms[GPU_MARKS];
void gpu_mark(int id) { (void)id; }                  /* GPU timing: not on Metal yet */

static id dev, queue, layer, lib;
static char gpu_name[128];
static int msaa_best = 1;
static id p2d[4], p3d[4], pz[4];                     /* by sample count: 1, 2, 4, 8 */
static id pshadow[2], pcopy, pcopy_ms, pblit;
static id depth_on, depth_nowrite, depth_off, depth_always, shadow_depth;
static id rt_tex, depth_tex, scene_tex, rdepth_tex, ms_tex, ms_depth;
static int rt_w, rt_h, ms_on, ms_pending, msi;
static id shadow_tex;
static int shadow_made, shadow_casc = -1;
static id atlas_tex, dummy_tex, dummy_depth, dummy_buf;
static int atlas_x, atlas_y, atlas_row, atlas_gen = 1;   /* gen: which filling of the atlas this is */
#define ATLAS 4096
static GpuParams params;
static int water_pass, glass_pass, draws_now, back_w, back_h, sync_now = -1;

/* the frames in flight: each has its command buffer (to wait for before the frame is used again) and the
 * buffer its data is written into */
#define FRAMES 3
typedef struct { id cb, buf; usize cap, used; id *old; int nold, capold; } Frame;
static Frame frames[FRAMES];
static int fi;                                       /* the frame being made */
static id cb, ucb, ublit, fblit, enc;               /* this frame's command buffers, their open encoders */
static int pass;                                     /* the open render encoder: 0 none, 1 the frame, 2 the shadow map */
static int mode;                                     /* what is bound in it: 0 nothing, 2 2D, 3 3D */
static id bound_vb, bound_tex;
typedef struct { id buf; usize off; u8 *p; } Alloc;
static Alloc scr;                                    /* the picture made on the CPU, for mode-5 quads */
static u32 scr_size[2] = {1, 1};
static int scr_dirty;
static Alloc inst;                                   /* the frame's instances */
static int inst_ok;

static id new_buffer(usize bytes) { return O(id, u64, u64)(dev, S("newBufferWithLength:options:"), bytes, 0 /* shared */); }
static void *contents(id b) { return O(void *)(b, S("contents")); }

static id new_texture(int w, int h, u32 fmt, u64 usage, int samples, int mipmapped) {
    id d = O(id, u64, u64, u64, i8)(mac_class("MTLTextureDescriptor"), S("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"),
                                    fmt, (u64)w, (u64)h, (i8)mipmapped);
    if (!d) return 0;
    if (samples > 1) {
        O(void, u64)(d, S("setTextureType:"), 4);                               /* 2D multisample */
        O(void, u64)(d, S("setSampleCount:"), (u64)samples);
    }
    O(void, u64)(d, S("setUsage:"), usage);
    O(void, u64)(d, S("setStorageMode:"), 2);                                   /* private: the GPU's own */
    return O(id, id)(dev, S("newTextureWithDescriptor:"), d);
}

static void release(id *o) { mac_release(*o); *o = 0; }

/* ---------------------------------------------------------------- frames */

/* room in this frame's buffer; it grows when needed (the old one kept until the frame is done) */
static Alloc arena(usize bytes) {
    Frame *f = &frames[fi];
    usize at = (f->used + 255) & ~(usize)255;
    if (!f->buf || at + bytes > f->cap) {
        if (f->buf) {
            if (f->nold == f->capold) {
                int nc = f->capold ? f->capold * 2 : 8;
                id *n = plat_alloc(sizeof(id) * (usize)nc);
                if (f->old) { mem_copy(n, f->old, sizeof(id) * (usize)f->nold); plat_free(f->old, sizeof(id) * (usize)f->capold); }
                f->old = n;
                f->capold = nc;
            }
            f->old[f->nold++] = f->buf;
        }
        f->cap = bytes * 2 > f->cap * 2 ? bytes * 2 : f->cap * 2;
        if (f->cap < (4u << 20)) f->cap = 4u << 20;
        f->buf = new_buffer(f->cap);
        at = 0;
    }
    Alloc a = {f->buf, at, f->buf ? (u8 *)contents(f->buf) + at : 0};
    f->used = at + bytes;
    return a;
}

static void frame_begin(void) {
    if (cb) return;
    Frame *f = &frames[fi];
    if (f->cb) {                                                                /* three frames back: done by now, nearly always */
        O(void)(f->cb, S("waitUntilCompleted"));
        release(&f->cb);
    }
    for (int i = 0; i < f->nold; i++) mac_release(f->old[i]);
    f->nold = 0;
    f->used = 0;
    ucb = mac_retain(O(id)(queue, S("commandBuffer")));
    cb = mac_retain(O(id)(queue, S("commandBuffer")));
    O(void)(ucb, S("enqueue"));                                                 /* the uploads run first */
    O(void)(cb, S("enqueue"));
    scr = (Alloc){dummy_buf, 0, 0};
    scr_size[0] = scr_size[1] = 1;
    scr_dirty = 1;
}

/* the blit encoder for this frame's uploads, which run before the frame */
static id uploads(void) {
    frame_begin();
    if (!ublit) ublit = O(id)(ucb, S("blitCommandEncoder"));
    return ublit;
}

static void end_encoder(void) {
    if (enc) {
        if (pass == 1 && ms_on) ms_pending = 0;                                 /* the 4x frame was resolved as it ended */
        O(void)(enc, S("endEncoding"));
        enc = 0;
    }
    if (fblit) { O(void)(fblit, S("endEncoding")); fblit = 0; }
    pass = mode = 0;
    bound_vb = bound_tex = 0;
}

static id frame_blit(void) {
    if (fblit) return fblit;
    end_encoder();
    fblit = O(id)(cb, S("blitCommandEncoder"));
    return fblit;
}

static void frame_end(void) {
    end_encoder();
    if (ublit) { O(void)(ublit, S("endEncoding")); ublit = 0; }
    O(void)(ucb, S("commit"));
    O(void)(cb, S("commit"));
    release(&ucb);
    frames[fi].cb = cb;                                                         /* kept: waited for when this frame comes round */
    cb = 0;
}

/* ---------------------------------------------------------------- pipelines */

static id function(const char *name) { return name ? O(id, id)(lib, S("newFunctionWithName:"), mac_str(name)) : 0; }

static id make_pipe(const char *vs, const char *fs, u32 color0, u32 color1, u32 depth, int samples, int blend, int write) {
    id d = O(id)(mac_class("MTLRenderPipelineDescriptor"), S("new"));
    id v = function(vs), f = function(fs);
    O(void, id)(d, S("setVertexFunction:"), v);
    if (f) O(void, id)(d, S("setFragmentFunction:"), f);
    id cas = O(id)(d, S("colorAttachments"));
    u32 fmts[2] = {color0, color1};
    for (int i = 0; i < 2; i++) {
        if (!fmts[i]) continue;
        id ca = O(id, u64)(cas, S("objectAtIndexedSubscript:"), (u64)i);
        O(void, u64)(ca, S("setPixelFormat:"), fmts[i]);
        if (!write) O(void, u64)(ca, S("setWriteMask:"), 0);
        if (blend) {                                                            /* premultiplied alpha everywhere */
            O(void, i8)(ca, S("setBlendingEnabled:"), 1);
            O(void, u64)(ca, S("setSourceRGBBlendFactor:"), 1);                /* one */
            O(void, u64)(ca, S("setSourceAlphaBlendFactor:"), 1);
            O(void, u64)(ca, S("setDestinationRGBBlendFactor:"), 5);           /* one minus source alpha */
            O(void, u64)(ca, S("setDestinationAlphaBlendFactor:"), 5);
        }
    }
    if (depth) O(void, u64)(d, S("setDepthAttachmentPixelFormat:"), depth);
    if (O(i8, void *)(d, S("respondsToSelector:"), S("setRasterSampleCount:"))) O(void, u64)(d, S("setRasterSampleCount:"), (u64)samples);
    else O(void, u64)(d, S("setSampleCount:"), (u64)samples);
    id err = 0;
    id p = v ? O(id, id, id *)(dev, S("newRenderPipelineStateWithDescriptor:error:"), d, &err) : 0;
    if (!p) mac_log("Metal pipeline", err ? O(const char *)(O(id)(err, S("localizedDescription")), S("UTF8String")) : vs);
    mac_release(v);
    mac_release(f);
    mac_release(d);
    return p;
}

static id depth_state(u64 cmp, int write) {
    id d = O(id)(mac_class("MTLDepthStencilDescriptor"), S("new"));
    O(void, u64)(d, S("setDepthCompareFunction:"), cmp);
    O(void, i8)(d, S("setDepthWriteEnabled:"), (i8)write);
    id s = O(id, id)(dev, S("newDepthStencilStateWithDescriptor:"), d);
    mac_release(d);
    return s;
}

static int log2i(int n) { int k = 0; while (n > 1) { n >>= 1; k++; } return k; }

/* the frame's pipelines for a sample count, made the first time it is used */
static int frame_pipes(int samples) {
    int k = log2i(samples);
    if (!p2d[k]) p2d[k] = make_pipe("vs2d", "ps2d", PF_BGRA8, 0, PF_D32F, samples, 1, 1);
    if (!p3d[k]) p3d[k] = make_pipe("vs3d", "ps3d", PF_BGRA8, 0, PF_D32F, samples, 1, 1);
    if (!pz[k]) pz[k] = make_pipe("vsblit", "psnone", PF_BGRA8, 0, PF_D32F, samples, 0, 0);
    return p2d[k] && p3d[k] && pz[k];
}

/* ---------------------------------------------------------------- start */

int gpu_init(void *window) {
    void *metal = mac_lib("/System/Library/Frameworks/Metal.framework/Metal");
    if (!metal || !mac_runtime()) return 0;
    if (window && !mac_lib("/System/Library/Frameworks/QuartzCore.framework/QuartzCore")) return 0;
    id (*create)(void) = 0;
    *(void **)&create = dlsym(metal, "MTLCreateSystemDefaultDevice");
    dev = create ? create() : 0;
    if (!dev) return 0;
    queue = O(id)(dev, S("newCommandQueue"));
    id err = 0;
    lib = O(id, id, id, id *)(dev, S("newLibraryWithSource:options:error:"), mac_str(shader_src), 0, &err);
    if (!lib) {
        mac_log("Metal shaders", err ? O(const char *)(O(id)(err, S("localizedDescription")), S("UTF8String")) : "not compiled");
        return 0;
    }
    for (u64 n = 2; n <= 8; n *= 2)
        if (O(i8, u64)(dev, S("supportsTextureSampleCount:"), n)) msaa_best = (int)n;
    pshadow[0] = make_pipe("vsshadow0", 0, 0, 0, PF_D32F, 1, 0, 1);
    pshadow[1] = make_pipe("vsshadow1", 0, 0, 0, PF_D32F, 1, 0, 1);
    pcopy = make_pipe("vsblit", "pscopy", PF_R32F, PF_BGRA8, 0, 1, 0, 1);
    pcopy_ms = make_pipe("vsblit", "pscopy_ms", PF_R32F, PF_BGRA8, 0, 1, 0, 1);
    pblit = make_pipe("vsblit", "psblit", PF_BGRA8, 0, 0, 1, 0, 1);
    depth_on = depth_state(CMP_GREATER, 1);                                     /* reversed depth: near is 1 */
    depth_nowrite = depth_state(CMP_GREATER, 0);
    depth_off = depth_state(CMP_ALWAYS, 0);
    depth_always = depth_state(CMP_ALWAYS, 1);
    shadow_depth = depth_state(CMP_LESS, 1);
    atlas_tex = new_texture(ATLAS, ATLAS, PF_BGRA8, TU_READ | TU_TARGET, 1, 0);
    dummy_tex = new_texture(1, 1, PF_BGRA8, TU_READ, 1, 0);
    dummy_depth = new_texture(1, 1, PF_D32F, TU_READ | TU_TARGET, 1, 0);
    dummy_buf = new_buffer(256);
    if (!queue || !frame_pipes(1) || !pblit || !depth_on || !depth_off || !atlas_tex || !dummy_tex || !dummy_depth || !dummy_buf)
        return 0;
    {                                                                           /* the atlas starts see-through */
        id c = O(id)(queue, S("commandBuffer"));
        id d = O(id)(mac_class("MTLRenderPassDescriptor"), S("renderPassDescriptor"));
        id ca = O(id, u64)(O(id)(d, S("colorAttachments")), S("objectAtIndexedSubscript:"), 0);
        O(void, id)(ca, S("setTexture:"), atlas_tex);
        O(void, u64)(ca, S("setLoadAction:"), LOAD_CLEAR);
        O(void, MtlClear)(ca, S("setClearColor:"), (MtlClear){0, 0, 0, 0});
        O(void, u64)(ca, S("setStoreAction:"), STORE_STORE);
        O(void)(O(id, id)(c, S("renderCommandEncoderWithDescriptor:"), d), S("endEncoding"));
        d = O(id)(mac_class("MTLRenderPassDescriptor"), S("renderPassDescriptor"));
        id da = O(id)(d, S("depthAttachment"));
        O(void, id)(da, S("setTexture:"), dummy_depth);
        O(void, u64)(da, S("setLoadAction:"), LOAD_CLEAR);
        O(void, f64)(da, S("setClearDepth:"), 1.0);
        O(void, u64)(da, S("setStoreAction:"), STORE_STORE);
        O(void)(O(id, id)(c, S("renderCommandEncoderWithDescriptor:"), d), S("endEncoding"));
        O(void)(c, S("commit"));
    }
    if (window) {                                                               /* the view shows our layer */
        layer = mac_retain(O(id)(mac_class("CAMetalLayer"), S("layer")));
        if (!layer) return 0;
        O(void, id)(layer, S("setDevice:"), dev);
        O(void, u64)(layer, S("setPixelFormat:"), PF_BGRA8);
        O(void, i8)(layer, S("setFramebufferOnly:"), 1);
        O(void, i8)(layer, S("setOpaque:"), 1);
        id w = O(id)((id)window, S("window"));
        if (w) O(void, f64)(layer, S("setContentsScale:"), O(f64)(w, S("backingScaleFactor")));
        O(void, id)((id)window, S("setLayer:"), layer);
        O(void, i8)((id)window, S("setWantsLayer:"), 1);
    }
    const char *name = O(const char *)(O(id)(dev, S("name")), S("UTF8String"));
    int k = 0;
    for (; name && k < 127 && name[k]; k++) gpu_name[k] = name[k];
    gpu_name[k] = 0;
    gpu_volume_ready = 1;
    tough_gpu_name = gpu_name[0] ? gpu_name : "GPU Metal";
    return 1;
}

int gpu_msaa_max(void) { return msaa_best; }

/* ---------------------------------------------------------------- targets */

static void ensure_shadow_map(void) {
    int size = tough_shadow_size <= 1024 ? 1024 : tough_shadow_size >= 4096 ? 4096 : 2048;
    if (shadow_made == size) return;
    if (pass == 2) end_encoder();
    release(&shadow_tex);                                                       /* a frame still drawing keeps its own */
    shadow_made = size;
    shadow_tex = new_texture(size * 2, size, PF_D32F, TU_READ | TU_TARGET, 1, 0);
}

static void ensure_target(int w, int h) {
    if (rt_tex && w == rt_w && h == rt_h) return;
    end_encoder();
    release(&rt_tex); release(&depth_tex); release(&scene_tex); release(&rdepth_tex); release(&ms_tex); release(&ms_depth);
    rt_w = w;
    rt_h = h;
    rt_tex = new_texture(w, h, PF_BGRA8, TU_READ | TU_TARGET, 1, 0);
    depth_tex = new_texture(w, h, PF_D32F, TU_READ | TU_TARGET, 1, 0);
    scene_tex = new_texture(w, h, PF_BGRA8, TU_READ | TU_TARGET, 1, 0);
    rdepth_tex = new_texture(w, h, PF_R32F, TU_READ | TU_TARGET, 1, 0);
    int samples = 1;                                                            /* the most asked for that the GPU takes */
    while (samples * 2 <= tough_msaa && samples * 2 <= msaa_best) samples *= 2;
    ms_on = 0;
    if (samples > 1 && frame_pipes(samples)) {
        ms_tex = new_texture(w, h, PF_BGRA8, TU_READ | TU_TARGET, samples, 0);
        ms_depth = new_texture(w, h, PF_D32F, TU_READ | TU_TARGET, samples, 0);
        ms_on = ms_tex && ms_depth;
    }
    if (!ms_on) { release(&ms_tex); release(&ms_depth); samples = 1; }
    msi = log2i(samples);
    ms_pending = 0;
}

/* the frame's render encoder: into the 4x target (or the plain one), its depth kept between passes */
static id mesh_texture(Image *img);
static void frame_pass(int clear_depth) {
    if (pass == 1) return;
    end_encoder();
    frame_begin();
    id d = O(id)(mac_class("MTLRenderPassDescriptor"), S("renderPassDescriptor"));
    id ca = O(id, u64)(O(id)(d, S("colorAttachments")), S("objectAtIndexedSubscript:"), 0);
    O(void, id)(ca, S("setTexture:"), ms_on ? ms_tex : rt_tex);
    O(void, u64)(ca, S("setLoadAction:"), LOAD_LOAD);
    if (ms_on) {                                                                /* kept for the next pass, and resolved */
        O(void, id)(ca, S("setResolveTexture:"), rt_tex);
        O(void, u64)(ca, S("setStoreAction:"), STORE_RESOLVE_TOO);
    } else O(void, u64)(ca, S("setStoreAction:"), STORE_STORE);
    id da = O(id)(d, S("depthAttachment"));
    O(void, id)(da, S("setTexture:"), ms_on ? ms_depth : depth_tex);
    O(void, u64)(da, S("setLoadAction:"), clear_depth ? LOAD_CLEAR : LOAD_LOAD);
    O(void, f64)(da, S("setClearDepth:"), 0.0);
    O(void, u64)(da, S("setStoreAction:"), STORE_STORE);
    enc = O(id, id)(cb, S("renderCommandEncoderWithDescriptor:"), d);
    pass = 1;
    mode = 0;
    O(void, MtlViewport)(enc, S("setViewport:"), (MtlViewport){0, 0, (f64)rt_w, (f64)rt_h, 0, 1});
    O(void, u64)(enc, S("setFrontFacingWinding:"), 0);                         /* our front faces are clockwise on screen */
    O(void, const void *, u64, u64)(enc, S("setVertexBytes:length:atIndex:"), &params, sizeof params, 0);
    O(void, const void *, u64, u64)(enc, S("setFragmentBytes:length:atIndex:"), &params, sizeof params, 0);
    O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), atlas_tex, 0);
    O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), dummy_tex, 2);
    O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), shadow_tex ? shadow_tex : dummy_depth, 3);
    O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), water_pass ? scene_tex : dummy_tex, 4);
    O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), water_pass ? rdepth_tex : dummy_tex, 5);
    id dt = g3d_detail_img ? mesh_texture(g3d_detail_img) : 0;                 /* the grain (g3d_detail) */
    O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), dt ? dt : dummy_tex, 8);
    scr_dirty = 1;
    bound_tex = dummy_tex;
}

/* the 4x frame resolved into rt_tex when it is to be shown or read: every frame pass resolves as it ends,
 * so only a frame that had none opens an empty one */
static void resolve_frame(void) {
    end_encoder();
    if (!ms_pending) return;
    ms_pending = 0;
    if (!ms_on) return;
    frame_pass(0);
    end_encoder();
}

void gpu_frame(int w, int h, const GpuParams *p) {
    static int last_msaa = -1;
    if (last_msaa != tough_msaa) { last_msaa = tough_msaa; rt_w = -1; }      /* changed: the targets again */
    /* the atlas starts over between frames once three quarters full (pictures then go in again as they are
     * drawn): it never runs out mid-frame, which would drop that frame's late pictures */
    if ((atlas_y + atlas_row) * 4 > ATLAS * 3) { atlas_x = atlas_y = atlas_row = 0; atlas_gen++; }
    frame_begin();
    ensure_target(w, h);
    gpu_draw_calls = draws_now;                                                 /* the frame before's */
    draws_now = 0;
    ms_pending = ms_on;
    params = *p;
    if (enc) {
        O(void, const void *, u64, u64)(enc, S("setVertexBytes:length:atIndex:"), &params, sizeof params, 0);
        O(void, const void *, u64, u64)(enc, S("setFragmentBytes:length:atIndex:"), &params, sizeof params, 0);
    }
    mode = 0;
}

static void bind_2d(void) {
    if (mode == 2) return;
    mode = 2;
    O(void, id)(enc, S("setRenderPipelineState:"), p2d[msi]);
    O(void, id)(enc, S("setDepthStencilState:"), depth_off);
    O(void, u64)(enc, S("setCullMode:"), CULL_NONE);
    O(void, u64)(enc, S("setTriangleFillMode:"), 0);
    bound_vb = 0;
}

static void bind_3d(void) {
    if (mode == 3) return;
    mode = 3;
    O(void, id)(enc, S("setRenderPipelineState:"), p3d[msi]);
    O(void, id)(enc, S("setDepthStencilState:"), water_pass || glass_pass ? depth_nowrite : depth_on);
    O(void, u64)(enc, S("setCullMode:"), CULL_BACK);
    O(void, u64)(enc, S("setTriangleFillMode:"), tough_wireframe ? 1 : 0);
    bound_vb = 0;
}

void gpu_quads(const GpuQuadVertex *v, int n) {
    if (n <= 0 || !rt_tex) return;
    frame_pass(0);
    bind_2d();
    Alloc a = arena(sizeof *v * (usize)n);
    if (!a.p) return;
    mem_copy(a.p, v, sizeof *v * (usize)n);
    if (scr_dirty) {
        O(void, id, u64, u64)(enc, S("setFragmentBuffer:offset:atIndex:"), scr.buf, scr.off, 1);
        O(void, const void *, u64, u64)(enc, S("setFragmentBytes:length:atIndex:"), scr_size, sizeof scr_size, 2);
        scr_dirty = 0;
    }
    O(void, id, u64, u64)(enc, S("setVertexBuffer:offset:atIndex:"), a.buf, a.off, 1);
    O(void, u64, u64, u64)(enc, S("drawPrimitives:vertexStart:vertexCount:"), 3 /* triangles */, 0, (u64)n);
    draws_now++;
}

/* the depth cleared: free when a pass starts, a full-screen triangle at depth 0 inside one */
void gpu_clear_depth(void) {
    if (!rt_tex) return;
    if (pass != 1) { frame_pass(1); return; }
    O(void, id)(enc, S("setRenderPipelineState:"), pz[msi]);
    O(void, id)(enc, S("setDepthStencilState:"), depth_always);
    O(void, u64)(enc, S("setCullMode:"), CULL_NONE);
    O(void, u64)(enc, S("setTriangleFillMode:"), 0);
    O(void, u64, u64, u64)(enc, S("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
    mode = 0;
}

/* ---------------------------------------------------------------- meshes and images */

typedef struct { f32 x, y, z, nx, ny, nz; u32 color; f32 u, v; u32 axes; } MeshVertex;
typedef struct { id vb, ib; u32 count; } GpuMesh;

/* data for the GPU's own memory: a staging buffer copied by this frame's uploads (released at once: the
 * command buffer holds it until the copy is done) */
static id gpu_buffer(const void *data, usize bytes) {
    id stage = O(id, const void *, u64, u64)(dev, S("newBufferWithBytes:length:options:"), data, bytes, 0);
    id b = O(id, u64, u64)(dev, S("newBufferWithLength:options:"), bytes, 2u << 4 /* private */);
    if (stage && b) O(void, id, u64, id, u64, u64)(uploads(), S("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:"), stage, 0, b, 0, bytes);
    mac_release(stage);
    if (!stage) release(&b);
    return b;
}

static void texture_upload(id tex, usize from, int x, int y, int w, int h, id buf) {
    O(void, id, u64, u64, u64, MtlSize, id, u64, u64, MtlSize)(uploads(),
        S("copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
        buf, from, (u64)w * 4, (u64)w * h * 4, (MtlSize){(u64)w, (u64)h, 1}, tex, 0, 0, (MtlSize){(u64)x, (u64)y, 0});
}

static u32 rgba8(u32 c) { return (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16 | 0xFF000000u; }

/* A mesh on the GPU: shared vertices and an index buffer. The colour belongs to the triangle in a
 * Mesh, so a vertex is copied only where triangles of different colours meet at it. */
static GpuMesh *upload_mesh(const Mesh *m) {
    usize corners = (usize)m->ntris * 3;
    MeshVertex *v = plat_alloc(sizeof *v * corners);
    u32 *idx = plat_alloc(sizeof(u32) * corners), *first = plat_alloc(sizeof(u32) * ((usize)m->nverts + 1));
    GpuMesh *g = plat_alloc(sizeof *g);
    u32 nv = 0;
    const MeshParts *P = g3d_mesh_parts(m);                                     /* a big mesh: its triangles part by part */
    const u32 *order = P && P->ntris == m->ntris ? P->order : 0;
    for (int t = 0; t < m->ntris; t++) {
        const Tri *tr = &m->tris[order ? order[t] : (u32)t];
        int corner[3] = {tr->a, tr->b, tr->c};
        u32 tcol = rgba8(tr->color);
        for (int k = 0; k < 3; k++) {
            int vi = corner[k];
            u32 at = first[vi];                                                 /* 1 + first copy of this vertex, 0 for none yet */
            u32 col = m->verts[vi].color ? rgba8(m->verts[vi].color & 0xFFFFFF) : tcol;
            if (!at || v[at - 1].color != col) {
                const Vertex *s = &m->verts[vi];
                MeshVertex *d = &v[nv];
                d->x = (f32)s->x / FX; d->y = (f32)s->y / FX; d->z = (f32)s->z / FX;
                d->nx = (f32)s->nx / FX; d->ny = (f32)s->ny / FX; d->nz = (f32)s->nz / FX;
                d->color = col;
                d->u = (f32)s->u / FX;
                d->v = (f32)s->v / FX;
                d->axes = s->uvax;
                at = ++nv;
                if (!first[vi]) first[vi] = at;
            }
            idx[t * 3 + k] = at - 1;
        }
    }
    g->vb = gpu_buffer(v, sizeof *v * nv);
    g->ib = gpu_buffer(idx, sizeof(u32) * corners);
    g->count = (u32)corners;
    plat_free(v, sizeof *v * corners);
    plat_free(idx, sizeof(u32) * corners);
    plat_free(first, sizeof(u32) * ((usize)m->nverts + 1));
    return g;
}

/* an image as a mesh texture: its own texture with a full mipmap chain, made on first use */
static id mesh_texture(Image *img) {
    if (img->gpu_tex) return img->gpu_tex;
    id t = new_texture(img->w, img->h, PF_BGRA8, TU_READ | TU_TARGET, 1, 1);
    usize bytes = (usize)img->w * img->h * 4;
    id stage = t ? O(id, const void *, u64, u64)(dev, S("newBufferWithBytes:length:options:"), img->px, bytes, 0) : 0;
    if (!stage) { release(&t); return 0; }
    texture_upload(t, 0, 0, 0, img->w, img->h, stage);
    O(void, id)(uploads(), S("generateMipmapsForTexture:"), t);
    mac_release(stage);
    img->gpu_tex = t;
    return t;
}

void gpu_texture_free(void *tex) { mac_release(tex); }

void gpu_mesh_free(void *gpu) {
    GpuMesh *g = gpu;
    if (!g) return;
    release(&g->vb);                                                            /* frames in flight hold their own */
    release(&g->ib);
    plat_free(g, sizeof *g);
}

/* images live in one big texture, packed in shelves on first use */
int gpu_image(Image *img, f32 *u0, f32 *v0, f32 *u1, f32 *v1) {
    if (img->gpu_ok != atlas_gen) {
        if (img->w > ATLAS || img->h > ATLAS) return 0;
        if (atlas_x + img->w > ATLAS) { atlas_x = 0; atlas_y += atlas_row + 1; atlas_row = 0; }
        if (atlas_y + img->h > ATLAS) return 0;                                 /* atlas full */
        img->gpu_x = atlas_x;
        img->gpu_y = atlas_y;
        atlas_x += img->w + 1;
        if (img->h > atlas_row) atlas_row = img->h;
        usize bytes = (usize)img->w * img->h * 4;
        uploads();
        Alloc a = arena(bytes);
        if (!a.p) return 0;
        mem_copy(a.p, img->px, bytes);
        texture_upload(atlas_tex, a.off, img->gpu_x, img->gpu_y, img->w, img->h, a.buf);
        img->gpu_ok = atlas_gen;
    }
    *u0 = (f32)img->gpu_x / ATLAS;
    *v0 = (f32)img->gpu_y / ATLAS;
    *u1 = (f32)(img->gpu_x + img->w) / ATLAS;
    *v1 = (f32)(img->gpu_y + img->h) / ATLAS;
    return 1;
}

/* a picture made on the CPU (gfx_copy, gfx_blit): into this frame's buffer, read by the next quads */
void gpu_screen_image(const u32 *pixels, int w, int h) {
    frame_begin();
    Alloc a = arena((usize)w * h * 4);
    if (!a.p) return;
    mem_copy(a.p, pixels, (usize)w * h * 4);
    scr = a;
    scr_size[0] = (u32)w;
    scr_size[1] = (u32)h;
    scr_dirty = 1;
}

/* ---------------------------------------------------------------- the passes */

int gpu_shadows_ready(void) { ensure_shadow_map(); return shadow_tex && pshadow[0] && pshadow[1] && shadow_depth; }

/* the sun's view: depth only into one half of the shadow map; both cascades in one encoder */
void gpu_shadow_begin(int c) {
    if (pass != 2 || c == 0) {
        end_encoder();
        frame_begin();
        id d = O(id)(mac_class("MTLRenderPassDescriptor"), S("renderPassDescriptor"));
        id da = O(id)(d, S("depthAttachment"));
        O(void, id)(da, S("setTexture:"), shadow_tex);
        O(void, u64)(da, S("setLoadAction:"), c == 0 ? LOAD_CLEAR : LOAD_LOAD);
        O(void, f64)(da, S("setClearDepth:"), 1.0);
        O(void, u64)(da, S("setStoreAction:"), STORE_STORE);
        enc = O(id, id)(cb, S("renderCommandEncoderWithDescriptor:"), d);
        pass = 2;
        O(void, const void *, u64, u64)(enc, S("setVertexBytes:length:atIndex:"), &params, sizeof params, 0);
        O(void, id)(enc, S("setDepthStencilState:"), shadow_depth);
        O(void, u64)(enc, S("setCullMode:"), CULL_NONE);
        O(void, f32, f32, f32)(enc, S("setDepthBias:slopeScale:clamp:"), 0, 2.5f, 0);
        O(void, u64)(enc, S("setDepthClipMode:"), 1);                           /* clamped, not clipped */
    }
    O(void, MtlViewport)(enc, S("setViewport:"), (MtlViewport){(f64)(c * shadow_made), 0, (f64)shadow_made, (f64)shadow_made, 0, 1});
    O(void, id)(enc, S("setRenderPipelineState:"), pshadow[c]);
    shadow_casc = c;
    mode = 4;
    bound_vb = 0;
}

/* back to the frame, the shadow map now to read (its encoder ends when the frame's starts) */
void gpu_shadow_end(void) { shadow_casc = -1; }

/* The sea is drawn last, over a copy of the frame so far, reading its depth (not writing it): its
 * reflections are rays marched through that depth. 0 when there is nothing to read. */
int gpu_water_begin(void) {
    if (!rt_tex || !scene_tex || !rdepth_tex || !(ms_on ? pcopy_ms : pcopy)) return 0;
    end_encoder();
    frame_begin();
    id d = O(id)(mac_class("MTLRenderPassDescriptor"), S("renderPassDescriptor"));
    id cas = O(id)(d, S("colorAttachments"));
    id targets[2] = {rdepth_tex, scene_tex};
    for (int i = 0; i < 2; i++) {
        id ca = O(id, u64)(cas, S("objectAtIndexedSubscript:"), (u64)i);
        O(void, id)(ca, S("setTexture:"), targets[i]);
        O(void, u64)(ca, S("setLoadAction:"), LOAD_DONTCARE);
        O(void, u64)(ca, S("setStoreAction:"), STORE_STORE);
    }
    id e = O(id, id)(cb, S("renderCommandEncoderWithDescriptor:"), d);
    O(void, id)(e, S("setRenderPipelineState:"), ms_on ? pcopy_ms : pcopy);
    O(void, id, u64)(e, S("setFragmentTexture:atIndex:"), ms_on ? ms_depth : depth_tex, 6);
    O(void, id, u64)(e, S("setFragmentTexture:atIndex:"), ms_on ? ms_tex : rt_tex, 7);
    O(void, u64, u64, u64)(e, S("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
    O(void)(e, S("endEncoding"));
    water_pass = 1;                                                             /* the frame's next encoder reads them */
    mode = 0;
    return 1;
}

void gpu_water_end(void) { water_pass = 0; mode = 0; }

/* glass, after all else: blended over what is behind it, the depth tested but not written */
int gpu_backdrop(void) { return 0; }                 /* no copy of the frame here yet: the glass is a see-through tint */
void gpu_glass_begin(void) { glass_pass = 1; mode = 0; }
void gpu_glass_end(void) { glass_pass = 0; mode = 0; }

/* the frame's instances, every pass's, in one upload; the draws below pick their part of it */
void gpu_instances(const GpuInstance *in, int n) {
    inst_ok = 0;
    if (n <= 0) return;
    frame_begin();
    inst = arena(sizeof *in * (usize)n);
    if (!inst.p) return;
    mem_copy(inst.p, in, sizeof *in * (usize)n);
    inst_ok = 1;
}

static void mesh_draw(Mesh *m, u32 index0, u32 count, int first, int n);
void gpu_mesh_draw(Mesh *m, int first, int n) { mesh_draw(m, 0, 0, first, n); }
void gpu_mesh_draw_part(Mesh *m, u32 index0, u32 count, int in) { if (count) mesh_draw(m, index0, count, in, 1); }

/* count 0: all of its triangles */
static void mesh_draw(Mesh *m, u32 index0, u32 count, int first, int n) {
    if (!inst_ok || n <= 0 || m->ntris <= 0 || !rt_tex) return;
    u32 mat = m->material & 255;
    if (shadow_casc >= 0 && (mat == MAT_WATER || mat == MAT_EMISSIVE || mat == MAT_GLASS || mat >= MAT_GLOW_ADD || m->material & MAT_NO_SHADOW)) return;   /* water, lamps, glass, the ground cast none */
    if (!m->gpu) m->gpu = upload_mesh(m);                                       /* first use */
    GpuMesh *g = m->gpu;
    if (!g->vb || !g->ib) return;
    if (shadow_casc < 0) {
        frame_pass(0);
        bind_3d();
        id tex = m->texture ? mesh_texture(m->texture) : 0;
        if (!tex) tex = dummy_tex;
        if (tex != bound_tex) {
            O(void, id, u64)(enc, S("setFragmentTexture:atIndex:"), tex, 2);
            bound_tex = tex;
        }
    } else if (pass != 2) return;
    if (g->vb != bound_vb) {
        O(void, id, u64, u64)(enc, S("setVertexBuffer:offset:atIndex:"), g->vb, 0, 1);
        bound_vb = g->vb;
    }
    O(void, id, u64, u64)(enc, S("setVertexBuffer:offset:atIndex:"), inst.buf, inst.off + sizeof(GpuInstance) * (usize)first, 2);
    O(void, u64, u64, u64, id, u64, u64)(enc, S("drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:"),
                                          3 /* triangles */, count ? count : g->count, 1 /* 32-bit */, g->ib, (u64)index0 * 4, (u64)n);
    draws_now++;
}

/* ---------------------------------------------------------------- present */

void gpu_present(const u32 *cpu_pixels, int w, int h, int client_w, int client_h) {
    if (client_w <= 0 || client_h <= 0) return;
    frame_begin();
    if (cpu_pixels) {                                                           /* a CPU-rendered frame: uploaded first */
        ensure_target(w, h);
        ms_pending = 0;
        usize bytes = (usize)w * h * 4;
        Alloc a = arena(bytes);
        if (a.p && rt_tex) {
            mem_copy(a.p, cpu_pixels, bytes);
            O(void, id, u64, u64, u64, MtlSize, id, u64, u64, MtlSize)(frame_blit(),
                S("copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
                a.buf, a.off, (u64)w * 4, bytes, (MtlSize){(u64)w, (u64)h, 1}, rt_tex, 0, 0, (MtlSize){0, 0, 0});
        }
    }
    resolve_frame();
    end_encoder();
    id drawable = 0;
    if (layer && rt_tex) {
        if (client_w != back_w || client_h != back_h) {
            O(void, MacSize)(layer, S("setDrawableSize:"), (MacSize){(f64)client_w, (f64)client_h});
            back_w = client_w;
            back_h = client_h;
        }
        if (sync_now != tough_vsync) {                                          /* vsync: each frame waits for the screen */
            sync_now = tough_vsync;
            if (O(i8, void *)(layer, S("respondsToSelector:"), S("setDisplaySyncEnabled:")))
                O(void, i8)(layer, S("setDisplaySyncEnabled:"), (i8)(tough_vsync != 0));
        }
        drawable = O(id)(layer, S("nextDrawable"));
    }
    if (drawable) {                                                             /* the frame stretched over the window */
        id d = O(id)(mac_class("MTLRenderPassDescriptor"), S("renderPassDescriptor"));
        id ca = O(id, u64)(O(id)(d, S("colorAttachments")), S("objectAtIndexedSubscript:"), 0);
        O(void, id)(ca, S("setTexture:"), O(id)(drawable, S("texture")));
        O(void, u64)(ca, S("setLoadAction:"), LOAD_DONTCARE);
        O(void, u64)(ca, S("setStoreAction:"), STORE_STORE);
        id e = O(id, id)(cb, S("renderCommandEncoderWithDescriptor:"), d);
        u32 smooth = tough_render_scale < 100;                                  /* drawn smaller: smooth, else pixel-exact */
        O(void, id)(e, S("setRenderPipelineState:"), pblit);
        O(void, id, u64)(e, S("setFragmentTexture:atIndex:"), rt_tex, 0);
        O(void, const void *, u64, u64)(e, S("setFragmentBytes:length:atIndex:"), &smooth, sizeof smooth, 0);
        O(void, u64, u64, u64)(e, S("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
        O(void)(e, S("endEncoding"));
        O(void, id)(cb, S("presentDrawable:"), drawable);
    }
    frame_end();
    fi = (fi + 1) % FRAMES;
}

int gpu_readback(u32 *dst, int w, int h) {
    if (!rt_tex || w != rt_w || h != rt_h) return 0;
    frame_begin();
    resolve_frame();
    usize bytes = (usize)w * h * 4;
    id rb = new_buffer(bytes);
    if (!rb) return 0;
    O(void, id, u64, u64, MtlSize, MtlSize, id, u64, u64, u64)(frame_blit(),
        S("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
        rt_tex, 0, 0, (MtlSize){0, 0, 0}, (MtlSize){(u64)w, (u64)h, 1}, rb, 0, (u64)w * 4, bytes);
    id done = cb;
    frame_end();
    O(void)(done, S("waitUntilCompleted"));
    mem_copy(dst, contents(rb), bytes);
    mac_release(rb);
    return 1;
}

/* not here yet: copies ahead of need (each mesh's is made at its first draw, uncapped), the water's depth
 * alone first */
void gpu_mesh_prepare(Mesh *m) { (void)m; }
int gpu_water_shade(void) { return 0; }
int gpu_uploads_deferred(void) { return 0; }
int gpu_light_grid(const GpuLightGrid *g) { (void)g; return 0; }   /* the nearest G3D_LIGHTS instead */
void gpu_scene_end(void) {}                                           /* clipped at white, as drawn */
int tough_upload_us = 6000;
