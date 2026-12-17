/*
 * Tough GPU back end: Direct3D 11, the GPU interface Windows itself provides.
 *
 * No SDK headers and no libraries: the COM interfaces are called through their virtual tables by
 * index, the structures are declared here, and d3d11.dll / d3dcompiler_47.dll (both part of Windows)
 * are loaded at run time. The shaders below are ours. If anything is missing, gpu_init returns 0 and
 * the engine keeps using its CPU renderer.
 *
 * Frame: everything is drawn into an offscreen texture of the render size (gfx_w x gfx_h), which is
 * then stretched to the window with point sampling (pixel-exact for pixel art) and presented.
 */
#include "tough.h"

#define WINAPI __stdcall
typedef i32 HRESULT;
typedef void *HANDLE;
typedef struct { u32 a; u16 b, c; u8 d[8]; } GUID;

/* call method `i` of a COM object: M(obj, i, return type, argument types...)(obj, args...) */
#define VT(o) (*(void ***)(o))
#define M(o, i, R, ...) ((R (WINAPI *)(void *, ##__VA_ARGS__))VT(o)[i])
#define RELEASE(o) do { if (o) { M(o, 2, u32)(o); (o) = 0; } } while (0)

__declspec(dllimport) HANDLE WINAPI LoadLibraryA(const char *);
__declspec(dllimport) void *WINAPI GetProcAddress(HANDLE, const char *);

/* ---------------------------------------------------------------- Direct3D / DXGI structures */
typedef struct { u32 width, height, refresh_num, refresh_den, format, scanline, scaling; } ModeDesc;
typedef struct { ModeDesc buffer; u32 samples, quality, usage, count; HANDLE window; i32 windowed;
                 u32 effect, flags; } SwapDesc;
typedef struct { u32 width, height, mips, array, format, samples, quality, usage, bind, cpu, misc; } TexDesc;
typedef struct { u32 bytes, usage, bind, cpu, misc, stride; } BufDesc;
typedef struct { const void *mem; u32 pitch, slice; } SubData;
typedef struct { void *data; u32 pitch, depth; } Mapped;
typedef struct { const char *name; u32 index, format, slot, offset, cls, step; } InputElem;
typedef struct { f32 x, y, w, h, zmin, zmax; } Viewport;
typedef struct { u32 fill, cull; i32 ccw, bias; f32 bias_clamp, slope_bias; i32 clip, scissor, msaa, aa_lines; } RasterDesc;
typedef struct { i32 enable; u32 src, dst, op, src_a, dst_a, op_a; u8 mask; } TargetBlend;
typedef struct { i32 alpha_to_coverage, independent; TargetBlend rt[8]; } BlendDesc;
typedef struct { u32 fail, depth_fail, pass, func; } StencilOp;
typedef struct { i32 depth; u32 write, func; i32 stencil; u8 read_mask, write_mask; StencilOp front, back; } DepthDesc;
typedef struct { u32 filter, u, v, w; f32 lod_bias; u32 aniso, cmp; f32 border[4], min_lod, max_lod; } SamplerDesc;
typedef struct { u32 left, top, front, right, bottom, back; } Box;

enum { FMT_RGBA32F = 2, FMT_RGB32F = 6, FMT_RG32F = 16, FMT_RGBA8 = 28, FMT_D32F = 40, FMT_R32U = 42, FMT_BGRA8 = 87 };
enum { BIND_VB = 1, BIND_IB = 2, BIND_CB = 4, BIND_SRV = 8, BIND_RT = 0x20, BIND_DS = 0x40 };
enum { USAGE_DEFAULT = 0, USAGE_IMMUTABLE = 1, USAGE_DYNAMIC = 2, USAGE_STAGING = 3 };
enum { CPU_WRITE = 0x10000, CPU_READ = 0x20000, MAP_READ = 1, MAP_DISCARD = 4 };

/* virtual table slots used below (order from the Direct3D 11 and DXGI interface definitions) */
enum { DEV_CreateBuffer = 3, DEV_CreateTexture2D = 5, DEV_CreateSRV = 7, DEV_CreateRTV = 9, DEV_CreateDSV = 10,
       DEV_CreateInputLayout = 11, DEV_CreateVS = 12, DEV_CreatePS = 15, DEV_CreateBlend = 20,
       DEV_CreateDepth = 21, DEV_CreateRaster = 22, DEV_CreateSampler = 23, DEV_CheckMSQuality = 30 };
enum { CTX_Begin = 27, CTX_End = 28, CTX_GetData = 29 };
enum { DEV_CreateQuery = 24 };
enum { CTX_VSSetCB = 7, CTX_PSSetSRV = 8, CTX_PSSetShader = 9, CTX_PSSetSamplers = 10, CTX_VSSetShader = 11,
       CTX_Draw = 13, CTX_Map = 14, CTX_Unmap = 15, CTX_PSSetCB = 16, CTX_IASetLayout = 17, CTX_IASetVB = 18,
       CTX_IASetIB = 19, CTX_DrawIndexedInstanced = 20, CTX_DrawInstanced = 21, CTX_IASetTopology = 24, CTX_OMSetRT = 33, CTX_OMSetBlend = 35, CTX_OMSetDepth = 36,
       CTX_RSSetState = 43, CTX_RSSetViewports = 44, CTX_CopyResource = 47, CTX_UpdateSub = 48,
       CTX_ClearRTV = 50, CTX_ClearDSV = 53, CTX_GenerateMips = 54, CTX_Resolve = 57 };
enum { SC_Present = 8, SC_GetBuffer = 9, SC_ResizeBuffers = 13 };
enum { BLOB_Ptr = 3, BLOB_Size = 4 };

static const GUID IID_Texture2D = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};
static const GUID IID_Factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
typedef struct { u16 name[128]; u32 vendor, device, subsys, revision; usize video, system, shared; u32 luid[2], flags; } AdapterDesc1;

/* ---------------------------------------------------------------- shaders (ours) */
static const char shader_src[] =
    "cbuffer P : register(b0) { float2 inv_size; float2 focal; float near_z; float fog_s; float fog_e;\n"
    "                           float ambient; float4 fog_color; float time; float sun; float shadows; float stexel;\n"
    "                           float4 vi0; float4 vi1; float4 vi2; float4 lightw;\n"
    "                           float4 sr[2]; float4 su[2]; float4 sf[2]; float4 sc[2]; float4 sunc; float4 skyz; float4 skyh;\n"
    "                           float4 nl; float4 lp[24]; float4 ld[24]; float4 lc[24]; float4 fbank[6]; float4 fbramp; float4 fogt; float4 lg; float4 hdr;\n"
    "                           float4 amb_up; float4 amb_dn; float4 grd; float4 haze; };\n"
    "Texture2D atlas : register(t0);\n"
    "Texture2D screen : register(t1);\n"
    "SamplerState pt : register(s0);\n"
    "SamplerState lin2 : register(s3);\n"
    /* 2D quads: solid, sprite, circle, shadow, lit ball, full-screen image */
    "struct Q { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 p : TEXCOORD1; float4 col : COLOR; uint mode : MODE; };\n"
    "struct QO { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 p : TEXCOORD1; float4 col : COLOR;\n"
    "            nointerpolation uint mode : MODE; };\n"
    "QO vs2d(Q v) { QO o; o.pos = float4(v.pos.x * 2 * inv_size.x - 1, 1 - v.pos.y * 2 * inv_size.y, 0, 1);\n"
    "  o.uv = v.uv; o.p = v.p; o.col = v.col; o.mode = v.mode; return o; }\n"
    /* liquid glass (gfx_glass, mode 9): p.xy the point from the centre, p.zw the half size, uv.x the corner radius,
       uv.y the flags and the press; the frame behind: backdrop (a quarter, blurred), backhalf (a half) */
    "Texture2D backdrop : register(t12);\n"
    "Texture2D backhalf : register(t13);\n"
    "cbuffer GL : register(b1) { float4 glight; };\n"
    "float3 g_back(float2 px, bool clr) { float2 uv = px * inv_size; float3 b = backdrop.SampleLevel(lin2, uv, 0).rgb;\n"
    "  return clr ? lerp(b, backhalf.SampleLevel(lin2, uv, 0).rgb, 0.75) : b; }\n"
    "float4 glass(QO v) {\n"
    "  float2 p = v.p.xy, hs = v.p.zw; float r = min(v.uv.x, min(hs.x, hs.y));\n"
    "  int f = (int)floor(v.uv.y); float press = saturate((frac(v.uv.y) - 0.05) / 0.85);\n"
    "  bool clr = (f & 1) != 0, contrast = (f & 2) != 0, frosted = (f & 4) != 0, solid = (f & 8) != 0, plain = (f & 16) != 0, noback = (f & 32) != 0;\n"
    "  float2 q = abs(p) - (hs - r); float d = length(max(q, 0)) + min(max(q.x, q.y), 0) - r;\n"
    "  float cover = saturate(0.5 - d / 1.5); if (cover <= 0) discard;\n"
    "  float2 n = (q.x > 0 || q.y > 0) ? normalize(max(q, 1e-4)) : (q.x > q.y ? float2(1, 0) : float2(0, 1));\n"
    "  n *= float2(p.x < 0 ? -1 : 1, p.y < 0 ? -1 : 1);\n"
    "  float size = 2 * min(hs.x, hs.y), bw = max(0.2 * size, 1);\n"
    "  float x = saturate(-d / bw), u = 1 - x, u4 = u * u * u * u;\n"
    "  float y = pow(max(1 - u4, 0), 0.25);\n"
    "  float slope = x < 1 ? u * u * u * pow(max(1 - u4, 1e-3), -0.75) : 0;\n"
    "  float nz = rsqrt(1 + slope * slope * 0.25);\n"
    "  float2 frag = v.pos.xy; float3 c;\n"
    "  if (frosted) {\n"
    "    c = noback ? float3(0.11, 0.14, 0.21) : lerp(g_back(frag, false), float3(0.11, 0.14, 0.21), 0.5) + 0.03;\n"
    "    if (solid) c = lerp(c, float3(0.11, 0.14, 0.21), 0.6);\n"
    "    float hl = 1 - smoothstep(0, 1.5, -d);\n"
    "    c += (0.10 + 0.12 * max(-n.y, 0)) * hl;\n"
    "  } else {\n"
    "    float refr = (solid ? 0.3 : 1) * (1 + 0.3 * press) * (contrast ? 0 : 1);\n"
    "    float off = 0.12 * size * (1 - y) * refr;\n"
    "    float2 sp = frag - n * off;\n"
    "    if (noback) c = float3(0.12, 0.15, 0.22);\n"
    "    else {\n"
    "      c = g_back(sp, clr);\n"
    "      if (!plain && !contrast) { float k = 1.5 * (1 - y); c.r = g_back(sp - n * k, clr).r; c.b = g_back(sp + n * k, clr).b; }\n"
    "    }\n"
    "    float lum = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
    "    c = lerp(lum.xxx, c, 1.35);\n"
    "    c = lerp(c, 1, 0.06 + 0.04 * (1 - lum));\n"
    "    c = lerp(c, c * 0.5, smoothstep(0.55, 0.95, lum) * 0.6);\n"
    "    c = lerp(c, v.col.rgb * (0.95 + 0.2 * lum), 0.86 * v.col.a);\n"
    "    if (solid || contrast) c = lerp(c, v.col.a > 0 ? v.col.rgb : float3(0.13, 0.15, 0.21), contrast ? 0.9 : 0.75);\n"
    "    float2 L = glight.xy; float dl = dot(n, L);\n"
    "    float f1 = 1 - nz, fres = f1 * f1 * f1 * f1 * 0.5 * (1 + 0.5 * press);\n"
    "    float band = 1 - smoothstep(0, max(bw * 0.3, 2), -d);\n"
    "    c += (fres + band * 0.35) * (max(dl, 0) + max(-dl, 0) * 0.4 + 0.12) * (1 + 0.5 * press);\n"
    "    c = lerp(c, 1, 0.3 * max(-n.y, 0) * (1 - smoothstep(0, 1.5, -d)));\n"
    "    c *= 1 - 0.12 * (1 - 0.6 * v.col.a) * saturate(dot(p / hs, -L) * 0.5 + 0.5);\n"
    "    c += 0.25 * press * (1 - 0.7 * length(p / hs));\n"
    "    if (contrast) c = lerp(c, 1, 0.8 * (1 - smoothstep(1, 2.5, -d)));\n"
    "  }\n"
    "  c += (frac(52.982 * frac(dot(frag, float2(0.06711056, 0.00583715)))) - 0.5) * (2.0 / 255);\n"
    "  return float4(saturate(c) * cover, cover);\n"
    "}\n"
    "float4 ps2d(QO v) : SV_Target {\n"
    "  if (v.mode == 9) return glass(v);\n"
    "  if (v.mode == 1) { float4 t = atlas.Sample(pt, v.uv); return float4(t.rgb * t.a, t.a); }\n"
    "  if (v.mode == 5) return float4(screen.Sample(pt, v.uv).rgb, 1);\n"
    "  if (v.mode == 6) { float a = atlas.Sample(pt, v.uv).a * v.col.a; return float4(v.col.rgb * a, a); }\n"
    "  if (v.mode == 7) { float a = atlas.Sample(lin2, v.uv).a * v.col.a; return float4(v.col.rgb * a, a); }\n"
    "  if (v.mode >= 2) {\n"
    "    float2 q = v.p.xy / v.p.zw;\n"
    "    if (dot(q, q) > 1) discard;\n"
    "    if (v.mode == 3) return float4(0, 0, 0, v.col.a);\n"
    "    if (v.mode == 4) {\n"
    "      float r = v.p.z, dx = v.p.x, dy = v.p.y, r2 = r * r;\n"
    "      float ex = dx + r * 0.4, ey = dy + r * 0.4, d = ex * ex + ey * ey;\n"
    "      float k = 270 - d * 230 / (r2 * 3);\n"
    "      k = max(k * (1024 - (dx * dx + dy * dy) * 380 / r2) / 1024, 28);\n"
    "      float3 c = floor(v.col.rgb * 255 + 0.5) * k / 256;\n"
    "      float spec = r2 / 14 + 1;\n"
    "      if (d < spec) c += (spec - d) * 230 / spec;\n"
    "      return float4(saturate(c / 255), 1);\n"
    "    }\n"
    "  }\n"
    "  return float4(v.col.rgb, 1);\n"
    "}\n"
    /* 3D meshes: per-instance model->view rows, Gouraud light, fog per pixel, reversed depth, optional
       texture (mipmapped, anisotropic) whose coordinates follow the instance scale. An atlas texture
       (tiles in lt.w x sc.w) repeats inside the tile the vertex names; the gradients come from the
       unwrapped coordinates, so the wrap leaves no seam, and they are capped so distant tiles do not
       blend into their neighbours. */
    "Texture2D meshtex : register(t2);\n"
    "SamplerState aniso : register(s1);\n"
    "Texture2D detailtex : register(t7);\n"     /* the grain (g3d_detail): red for the ground, green for walls */
    "struct MV { float3 pos : POSITION; float3 nrm : NORMAL; float4 col : COLOR; float2 uv : TEXCOORD0; uint ax : AXES;\n"
    "            float4 r0 : INST0; float4 r1 : INST1; float4 r2 : INST2; float4 lt : INST3; float4 tint : INST4;\n"
    "            float4 sc : INST5; float4 wd : INST6; };\n"
    "struct MO { float4 pos : SV_Position; float3 base : COLOR; float fog : FOG; float2 uv : TEXCOORD0;\n"
    "            nointerpolation float tex : TEX; nointerpolation float4 rect : RECT;\n"
    "            float3 vpos : VPOS; float3 wpos : WPOS; float3 wn : WNRM; float2 wave : WAVE;\n"
    "            nointerpolation float mat : MAT; float3 diffc : DIFF; float3 ls0 : LS0; float3 ls1 : LS1;\n"
    "            float3 vn : VNRM; float3 alb : ALB; nointerpolation uint lmask : LMASK; };\n"
    /* Shadows: the sun's view in two cascades (near and sharp, far and coarse) side by side in one depth
       map; a point's place in it comes from its view-space position, turned back to the world (relative to
       the camera) with the camera's rotation. */
    "Texture2D shadowmap : register(t3);\n"
    "SamplerComparisonState cmp : register(s2);\n"
    "float3 to_light(float3 vp, int c) { float3 w = float3(dot(vi0.xyz, vp), dot(vi1.xyz, vp), dot(vi2.xyz, vp)) - sc[c].xyz;\n"
    "  return float3(dot(sr[c].xyz, w), dot(su[c].xyz, w), dot(sf[c].xyz, w)); }\n"
    "float shadow_at(float3 l, float c) { float2 uv = float2(l.x * 0.5 + 0.5, 0.5 - l.y * 0.5); float d = l.z * 0.5 + 0.5;\n"
    "  if (uv.x < 0 || uv.x > 1 || uv.y < 0 || uv.y > 1 || d > 1) return 1;\n"
    "  float2 t = float2((uv.x + c) * 0.5, uv.y), k = float2(stexel * 0.5, stexel); float s = 0;\n"
    "  [unroll] for (int i = -1; i <= 1; i++) [unroll] for (int j = -1; j <= 1; j++)\n"
    "    s += shadowmap.SampleCmpLevelZero(cmp, t + float2(i, j) * k, d - 0.0005);\n"
    "  return s / 9; }\n"
    /* Water: six trains of waves heading for the shore (deep water: speed from the wavelength), summed
       in the vertex shader; ripples, reflection of the sky (Fresnel), the sun's glitter, whitecaps and
       the surf in the shallows per pixel. */
    "static const float4 WD[6] = { float4(-0.16, -0.99, 27, 0.15), float4(0.38, -0.92, 16, 0.085),\n"
    "  float4(-0.58, -0.81, 9.5, 0.05), float4(0.12, -0.99, 5.8, 0.026), float4(0.83, -0.56, 3.6, 0.013),\n"
    "  float4(-0.9, -0.44, 2.3, 0.007) };\n"
    "float3 waves(float2 p, float t) { float h = 0, gx = 0, gz = 0;\n"
    "  [unroll] for (int i = 0; i < 6; i++) { float k = 6.2831853 / WD[i].z, w = sqrt(9.81 * k);\n"
    "    float s, c; sincos(k * dot(WD[i].xy, p) - w * t + i * 1.7, s, c);\n"
    "    h += WD[i].w * s; gx += WD[i].w * k * WD[i].x * c; gz += WD[i].w * k * WD[i].y * c; }\n"
    "  return float3(h, gx, gz); }\n"
    "float hash2(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise2(float2 p) { float2 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(hash2(i), hash2(i + float2(1, 0)), f.x), lerp(hash2(i + float2(0, 1)), hash2(i + 1), f.x), f.y); }\n"
    "float4 shadow_pos(MV v, int c) { float4 p = float4(v.pos, 1); float3 vp = float3(dot(v.r0, p), dot(v.r1, p), dot(v.r2, p));\n"
    "  float3 l = to_light(vp, c); return float4(l.x, l.y, l.z * 0.5 + 0.5, 1); }\n"
    "float4 vsshadow0(MV v) : SV_Position { return shadow_pos(v, 0); }\n"
    "float4 vsshadow1(MV v) : SV_Position { return shadow_pos(v, 1); }\n"
    "MO vs3d(MV v) { MO o; float3 pos = v.pos, wn = float3(0, 1, 0);\n"
    "  o.wpos = v.pos + v.wd.xyz; o.wave = float2(0, 0); o.mat = v.wd.w;\n"
    "  if (v.wd.w > 0.5 && v.wd.w < 1.5) { float3 w = waves(o.wpos.xz, time) * v.uv.x;\n"
    "    pos.y += w.x; o.wpos.y += w.x; wn = normalize(float3(-w.y, 1, -w.z)); o.wave = float2(w.x / 0.3, v.uv.y); }\n"
    "  float4 p = float4(pos, 1);\n"
    "  float3 vp = float3(dot(v.r0, p), dot(v.r1, p), dot(v.r2, p));\n"
    "  o.pos = float4(vp.x * focal.x, vp.y * focal.y, near_z, vp.z);\n"
    "  if (v.wd.w > 2.5) wn = normalize(float3(dot(v.r0.xyz, v.nrm), dot(v.r1.xyz, v.nrm), dot(v.r2.xyz, v.nrm)));\n"
    "  o.vpos = vp; o.wn = wn; o.ls0 = to_light(vp, 0); o.ls1 = to_light(vp, 1);\n"
    "  float3 col = v.col.rgb * v.tint.rgb; float dl = max(dot(v.nrm, v.lt.xyz), 0) * (256 - ambient) * sun;\n"
    "  bool unlit = v.wd.w > 0.5 && v.wd.w < 2.5;\n"
    "  float3 vn = float3(dot(v.r0.xyz, v.nrm), dot(v.r1.xyz, v.nrm), dot(v.r2.xyz, v.nrm));\n"
    "  o.vn = vn * rsqrt(max(dot(vn, vn), 1e-8)); o.alb = unlit ? float3(0, 0, 0) : col;\n"
    /* the ambient by the way it faces: the sky's from above, the ground's from below (g3d_ambient_sky) */
    "  float3 hemi = lerp(amb_dn.rgb, amb_up.rgb, saturate(dot(vi1.xyz, o.vn) * 0.5 + 0.5));\n"
    "  o.base = unlit ? col : col * hemi * ambient / 256; o.diffc = unlit ? float3(0, 0, 0) : col * dl * sunc.rgb / 256;\n"
    "  o.lmask = (uint)v.tint.w;\n"
    "  o.fog = vp.z;\n"                               /* depth; fog per pixel, right on big triangles too */
    "  float4 s = float4(v.sc.xyz, 1);\n"
    "  o.uv = float2(v.uv.x * s[v.ax & 3], v.uv.y * s[(v.ax >> 2) & 3]);\n"
    "  o.tex = (v.lt.w > 0.5 && (v.ax & 16) == 0) ? 1 : 0;\n"
    "  uint tx = (uint)max(v.lt.w, 1), ty = (uint)max(v.sc.w, 1), t = (v.ax >> 8) & 255;\n"
    "  o.rect = float4((float)(t % tx) / tx, (float)(t / tx % ty) / ty, 1.0 / tx, 1.0 / ty); return o; }\n"
    "Texture2D scene : register(t4);\n"
    "Texture2D sdepth : register(t5);\n"
    "Texture2DMS<float> msdepth : register(t6);\n"
    /* A ray from the water through the frame drawn so far (view space): it steps out, growing, until it
       is just behind what the depth buffer holds there, homes in on the crossing, and takes the colour
       found; fading out towards the screen's edges, where what it would meet is not drawn. */
    "float4 trace(float3 P, float3 R) { float3 Q = P; float st = max(0.2, P.z * 0.015);\n"
    "  [loop] for (int i = 0; i < 44; i++) { Q += R * st; st *= 1.11;\n"
    "    if (Q.z < near_z * 4) break;\n"
    "    float2 nd = float2(Q.x * focal.x, Q.y * focal.y) / Q.z;\n"
    "    if (abs(nd.x) > 1 || abs(nd.y) > 1) break;\n"
    "    float2 uv = float2(nd.x * 0.5 + 0.5, 0.5 - nd.y * 0.5);\n"
    "    float d = sdepth.SampleLevel(pt, uv, 0).r; if (d <= 0) continue;\n"
    "    float zs = near_z / d;\n"
    "    if (Q.z > zs && Q.z < zs + st * 2.5 + 1) {\n"
    "      float3 A = Q - R * st, B = Q;\n"
    "      [unroll] for (int j = 0; j < 6; j++) { float3 Mq = (A + B) * 0.5; float2 n2 = float2(Mq.x * focal.x, Mq.y * focal.y) / Mq.z;\n"
    "        float2 u2 = float2(n2.x * 0.5 + 0.5, 0.5 - n2.y * 0.5); float z2 = near_z / max(sdepth.SampleLevel(pt, u2, 0).r, 1e-9);\n"
    "        if (Mq.z > z2) B = Mq; else A = Mq; uv = u2; nd = n2; }\n"
    "      float2 e = saturate((1 - abs(nd)) * 5);\n"
    "      return float4(scene.SampleLevel(aniso, uv, 0).rgb, e.x * e.y * saturate(1.3 - i / 44.0)); } }\n"
    "  return float4(0, 0, 0, 0); }\n"
    "float3 sky_at(float3 r) { return r.y < 0 ? skyh.rgb * 0.8 : lerp(skyh.rgb, skyz.rgb, pow(saturate(r.y), 0.45)); }\n"
    /* The sea, lit as water is (all in the world's axes): what comes up out of it - the Black Sea's own
       dark green-blue, and the sand under the shallows dimmed by the water on the way down and back -
       lit by the sun and the sky; the sky mirrored, as much as Fresnel's law (Schlick, 2 % head on)
       gives; the sun's glitter from the waves too small to model, a Beckmann spread of slopes after Cox
       and Munk (wind ~5 m/s), wider far off where the modelled waves are filtered away (as Bruneton,
       Neyret and Holzschuch do); foam on top. Bright glitter is rolled off instead of clipped. In a shadow
       (sh: the sun's share, 0 to 1) the water keeps the sky it mirrors but loses the sun: its glitter, and
       the sunlight scattered up out of it, so a shadow on the sea is a soft darkening, as on the real one. */
    "float3 water(MO v, float sh) { float t = time; float2 p = v.wpos.xz, g = float2(0, 0);\n"
    "  [unroll] for (int i = 0; i < 4; i++) { float a = i * 2.39996 + 0.6, k = 6.2831853 / (1.1 + i * 0.63);\n"
    "    float2 d = float2(cos(a), sin(a)); g += d * cos(k * dot(d, p) - sqrt(9.81 * k) * t + i * 3.1) * k * 0.0036; }\n"
    "  float near = saturate(1 - v.vpos.z / 220); g *= near * near;\n"        /* ripples fade: no shimmer far off */
    "  float3 nw = normalize(v.wn + float3(-g.x, 0, -g.y));\n"
    "  float3 Vv = normalize(-v.vpos), Vw = normalize(float3(dot(vi0.xyz, Vv), dot(vi1.xyz, Vv), dot(vi2.xyz, Vv)));\n"
    "  float3 Lw = normalize(lightw.xyz), Rw = reflect(-Vw, nw);\n"
    "  float day = saturate(ambient / 190 + sun * 0.25), amb = ambient / 256;\n"
    "  float3 E = sunc.rgb * sun * saturate(Lw.y) * (1 - amb) * 1.4 * sh + lerp(float3(1, 1, 1), skyz.rgb * 1.6, 0.35) * amb;\n"   /* light falling on it */
    "  float depth = max(v.wave.y, 0);\n"
    "  float3 T = exp(-float3(0.42, 0.1, 0.12) * depth * 2.2);\n"       /* red goes first; the CDOM takes blue too */
    "  float3 body = (float3(0.02, 0.066, 0.08) * (1 - T) + float3(0.8, 0.74, 0.58) * T) * E;\n"
    "  float nv = saturate(dot(nw, Vw)), F = 0.02 + 0.98 * pow(1 - nv, 5);\n"
    "  float3 nr = normalize(lerp(float3(0, 1, 0), nw, 0.55));\n"                 /* calmer for the mirror */
    "  float3 Rr = reflect(-Vw, nr), Rv = Rr.x * vi0.xyz + Rr.y * vi1.xyz + Rr.z * vi2.xyz;\n"
    "  float4 h = Rr.y > -0.05 ? trace(v.vpos, normalize(Rv)) : float4(0, 0, 0, 0);\n"
    "  float3 refl = lerp(sky_at(Rw) * day, h.rgb, h.a);\n"
    "  float3 c = body * (1 - F) + refl * F;\n"
    "  float3 H = normalize(Lw + Vw); float nh = max(dot(nw, H), 1e-3), c2 = nh * nh;\n"
    "  float m2 = clamp(0.012 + v.vpos.z * 0.00008, 0.012, 0.075);\n"           /* the slopes' variance */
    "  float D = exp(-(1 - c2) / (c2 * m2)) / (3.14159 * m2 * c2 * c2);\n"
    "  float Fh = 0.02 + 0.98 * pow(1 - saturate(dot(H, Vw)), 5);\n"
    "  c += sunc.rgb * sun * step(0, Lw.y) * D * Fh / (4 * max(nv, 0.08)) * 1.6 * sh;\n"
    "  c = c < 0.8 ? c : 0.8 + 0.2 * (1 - exp(-(c - 0.8) * 5));\n"         /* glitter rolls off to white */
    "  float diff = amb + saturate(dot(nw, Lw)) * (1 - amb) * sun * (0.35 + 0.65 * sh);\n"
    "  float nz = vnoise2(p * 0.35 + float2(t * 0.05, 0)) * 0.6 + vnoise2(p * 1.3) * 0.4;\n"
    "  float band = frac(depth * 0.9 + t * 0.16 + nz * 0.25);\n"
    "  float lines = saturate(1 - abs(band - 0.88) / 0.07) * saturate(1 - depth / 2.4) * smoothstep(0.3, 0.6, nz);\n"
    "  float swash = saturate(1 - depth / 0.4) * smoothstep(0.25, 0.55, vnoise2(p * 2 + t * 0.3));\n"
    "  float caps = smoothstep(0.8, 1.0, v.wave.x) * smoothstep(0.6, 0.85, vnoise2(p * 0.6 + t * 0.12)) * saturate(depth / 3 - 1) * near * near;\n"
    "  float foam = saturate(lines + swash + caps * 0.8);\n"
    "  return lerp(c, float3(0.9, 0.93, 0.95) * (0.3 + 0.7 * diff) * day, foam * 0.9); }\n"
    /* the frame's own lights (headlamps, lamps): spots and points, fading out to their reach */
    "float3 own_lights(float3 P, float3 n, uint m) { float3 s = float3(0, 0, 0); int cnt = (int)nl.x;\n"
    "  if (dot(P, P) > nl.y * nl.y) return s;\n"
    "  for (int i = 0; i < cnt; i++) { if (m == 0) break; uint bit = m & 1; m = m >> 1; if (bit == 0) continue;\n"
    "    float3 d = lp[i].xyz - P; float dd = dot(d, d), r = lp[i].w;\n"
    "    if (dd > r * r) continue;\n"
    "    float dist = sqrt(dd); float3 L = d / max(dist, 0.001); float att = 1 - dist / r; att *= att;\n"
    "    float spot = ld[i].w < -1.5 ? 1 : smoothstep(ld[i].w, lc[i].w, dot(-L, ld[i].xyz));\n"
    "    s += lc[i].rgb * att * spot * saturate(dot(n, L) * 0.5 + 0.5); }\n"
    "  return s; }\n"
    /* the lights by cell of the ground round the eye: each lit per pixel, an inverse square to a quarter of its
       reach, smoothly to nothing at its reach, its cone's edge soft; as many as reach the cell */
    "Buffer<float4> glt : register(t8);\n"
    "Buffer<uint2> gcell : register(t9);\n"
    "Buffer<uint> gidx : register(t10);\n"
    "float3 grid_lights(float3 P, float3 n) { float3 s = float3(0, 0, 0);\n"
    "  float2 g = (float2(dot(vi0.xyz, P), dot(vi2.xyz, P)) + lg.x) * lg.y;\n"
    "  if (g.x < 0 || g.y < 0 || g.x >= lg.z || g.y >= lg.z) return s;\n"
    "  uint2 cr = gcell[(uint)g.y * (uint)lg.z + (uint)g.x];\n"
    "  [loop] for (uint i = 0; i < cr.y; i++) { uint k = gidx[cr.x + i] * 3; float4 a = glt[k], b = glt[k + 1], c = glt[k + 2];\n"
    "    float3 d = a.xyz - P; float dd = dot(d, d), r2 = a.w * a.w; if (dd >= r2) continue;\n"
    "    float3 L = d * rsqrt(max(dd, 1e-6)); float x = dd / r2, w = saturate(1 - x * x); w *= w;\n"
    "    float q = r2 * 0.0625, spot = b.w < -1.5 ? 1 : smoothstep(b.w, c.w, dot(-L, b.xyz));\n"
    "    s += c.rgb * (w * q / (dd + q)) * spot * saturate((dot(n, L) + 0.35) / 1.35); }\n"
    "  return s; }\n"
    /* the grade, as a film's (g3d_grade): greyer by grd.y, an S through the mid-tones by grd.x, the light warmed and
       the shade cooled by grd.z (cooler all through below 0); light beyond white kept as it is */
    "float3 graded(float3 c) { if (grd.w < 0.5) return c;\n"
    "  float l = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
    "  float3 g = lerp(float3(l, l, l), c, grd.y), q = saturate(g), over = max(g - 1, 0);\n"
    "  g = lerp(q, q * q * (3 - 2 * q), grd.x) + over;\n"
    "  float hi = smoothstep(0.12, 0.8, l), w = grd.z;\n"
    "  return g * lerp(float3(1 - 0.02 * w, 1 - 0.004 * w, 1 + 0.03 * w), float3(1 + 0.05 * w, 1 + 0.012 * w, 1 - 0.06 * w), w > 0 ? hi : 1); }\n"
    "float4 ps3d(MO v) : SV_Target { float sh = 1, sheen = 0;\n"
    "  if (shadows > 0.5 && (v.mat < 1.5 || v.mat > 2.5))\n"
    "    sh = abs(v.ls0.x) < 0.96 && abs(v.ls0.y) < 0.96 ? shadow_at(v.ls0, 0) : shadow_at(v.ls1, 1);\n"
    "  float3 c = v.base + v.diffc * sh;\n"
    "  if (lg.w > 0.5 && (v.mat < 0.5 || v.mat > 2.5)) {\n"   /* added in linear light, back to the screen's code */
    "    float3 Ls = grid_lights(v.vpos, normalize(v.vn));\n"
    "    if (dot(Ls, Ls) > 0) c = pow(max(pow(max(c, 1e-5), 2.2) + pow(max(v.alb, 1e-5), 2.2) * Ls, 1e-5), 1 / 2.2); }\n"
    "  else if (nl.x > 0.5 && (v.mat < 0.5 || v.mat > 2.5)) c += v.alb * own_lights(v.vpos, normalize(v.vn), v.lmask);\n"
    "  float2 gx = ddx(v.uv), gy = ddy(v.uv);\n"
    "  if (v.mat > 0.5 && v.mat < 1.5) c = water(v, sh);\n"
    "  else {\n"
    "  if (v.mat > 1.5 && v.mat < 2.5) c = v.base;\n"   /* emissive: its own colour, through its texture if it has one (a lit sign) */
    "  if (v.tex > 0.5) {\n"
    "    float2 uv = v.uv;\n"
    "    if (v.rect.z < 1 || v.rect.w < 1) {\n"
    "      gx *= v.rect.zw; gy *= v.rect.zw;\n"
    "      float m = max(length(gx), length(gy)), lim = min(v.rect.z, v.rect.w) / 8;\n"
    "      if (m > lim) { gx *= lim / m; gy *= lim / m; }\n"
    /* a tile repeats inside the atlas: the filter must not reach over its edge into the next tile, or
     * every repeat draws a line of the neighbour across the surface. Kept half the footprint inside. */
    "      float tw, th; meshtex.GetDimensions(tw, th);\n"
    "      float2 h = max(0.5 / float2(tw, th), 0.5 * max(abs(gx), abs(gy)));\n"
    "      h = min(h, v.rect.zw * 0.25);\n"
    "      uv = v.rect.xy + clamp(frac(v.uv) * v.rect.zw, h, v.rect.zw - h);\n"
    "    }\n"
    "    float4 tx = meshtex.SampleGrad(aniso, uv, gx, gy);\n"
    "    c *= tx.rgb; if (v.mat < 0.5 && haze.z > 0.5) sheen = 1 - tx.a;\n"
    /* the grain near the eye, where the world puts it: the ground's (red) on what faces up, a wall's (green)
       along a wall; a coarser copy across it; faded out with distance, and off glass */
    "    if (amb_dn.w > 0 && v.mat < 0.5) {\n"
    "      float3 n = normalize(v.vn), nw = float3(dot(vi0.xyz, n), dot(vi1.xyz, n), dot(vi2.xyz, n));\n"
    "      float wall = abs(nw.y) > 0.7 ? 0 : 1; float2 hd = nw.xz * rsqrt(max(dot(nw.xz, nw.xz), 1e-6));\n"
    "      float2 q = lerp(v.wpos.xz, float2(dot(v.wpos.xz, float2(-hd.y, hd.x)), v.wpos.y), wall) / amb_dn.w;\n"
    "      float2 qx = ddx(q), qy = ddy(q), q2 = q * 0.229 + 0.31;\n"
    "      float2 d1 = detailtex.SampleGrad(aniso, q, qx, qy).rg, d2 = detailtex.SampleGrad(aniso, q2, qx * 0.229, qy * 0.229).rg;\n"
    "      float g = lerp(d1.x, d1.y, wall) - 0.5 + (lerp(d2.x, d2.y, wall) - 0.5) * 0.6;\n"
    "      c *= 1 + g * lerp(0.6, 0.34, wall) * (1 - smoothstep(5, 45, v.vpos.z)) * (1 - sheen); }\n"
    "  }}\n"
    /* a texel's sheen (its alpha below one): the sky mirrored as Fresnel's law gives, sharper the stronger; the
       sun's glint. Wet ground: darker, and mirrors in pools where the noise dips (g3d_wet). */
    "  if (v.mat < 0.5 && (sheen > 0.003 || amb_up.w > 0)) {\n"
    "    float3 n = normalize(v.vn), Vd = normalize(-v.vpos);\n"
    "    if (amb_up.w > 0 && dot(vi1.xyz, n) > 0.6) {\n"
    "      float pn = vnoise2(v.wpos.xz * 0.21) * 0.65 + vnoise2(v.wpos.xz * 0.83 + 7) * 0.35;\n"
    "      float wk = amb_up.w * (0.3 + 0.7 * smoothstep(0.62 - 0.22 * amb_up.w, 0.7 - 0.2 * amb_up.w, 1 - pn));\n"
    "      c *= 1 - 0.35 * wk; sheen = max(sheen, wk * 0.92); }\n"
    "    if (sheen > 0.003) {\n"
    "      float3 V0 = float3(vi0.x, vi1.x, vi2.x), V1 = float3(vi0.y, vi1.y, vi2.y), V2 = float3(vi0.z, vi1.z, vi2.z);\n"
    "      float3 L = normalize(float3(dot(V0, lightw.xyz), dot(V1, lightw.xyz), dot(V2, lightw.xyz)));\n"
    "      float nv = saturate(dot(n, Vd)), R = sheen * (0.08 + 0.92 * pow(1 - nv, 4));\n"
    "      float3 Rv = reflect(-Vd, n), Rw = float3(dot(vi0.xyz, Rv), dot(vi1.xyz, Rv), dot(vi2.xyz, Rv));\n"
    "      float nh = saturate(dot(n, normalize(L + Vd))), day = saturate(ambient / 190 + sun * 0.25);\n"
    "      c = c * (1 - R) + sky_at(Rw) * day * R;\n"
    "      c += sunc.rgb * pow(nh, lerp(40, 900, sheen * sheen)) * sheen * lerp(0.25, 3, sheen) * sun * sh; } }\n"
    "  if (v.mat > 4.5) {\n"                         /* metallic and pearl paint: flakes under a clear coat */
    "    float3 V0 = float3(vi0.x, vi1.x, vi2.x), V1 = float3(vi0.y, vi1.y, vi2.y), V2 = float3(vi0.z, vi1.z, vi2.z);\n"
    "    float3 n = normalize(v.wn), Vd = normalize(-v.vpos);\n"
    "    float3 L = normalize(float3(dot(V0, lightw.xyz), dot(V1, lightw.xyz), dot(V2, lightw.xyz)));\n"
    "    float3 H = normalize(L + Vd); float nh = saturate(dot(n, H)), nv = saturate(dot(n, Vd));\n"
    "    float up = dot(reflect(-Vd, n), float3(V0.y, V1.y, V2.y));\n"
    "    float3 sky = lerp(fog_color.rgb, float3(0.42, 0.6, 0.85), saturate(up)) * (0.3 + 0.7 * sun);\n"
    "    float F = 0.05 + 0.95 * pow(1 - nv, 5);\n"
    "    c = c * (0.72 + 0.4 * nv) + v.alb * sky * 0.3 * (0.4 + 0.6 * nv);\n"      /* the flakes: the sky in the paint's own colour, brightest head on */
    "    c = lerp(c, sky, F * 0.55);\n"                                            /* the clear coat mirrors at a glance */
    "    c += sunc.rgb * (pow(nh, 260) * 1.8 + pow(nh, 22) * 0.35 * v.alb + pow(nh, 6) * 0.06) * sun * sh;\n"
    "    if (v.mat > 5.5) c += pow(1 - nv, 2.2) * float3(0.05, 0.03, 0.085) * (0.35 + 0.65 * sun);\n"   /* pearl: violet at the edges */
    "  }\n"
    "  if (v.mat > 2.5 && v.mat < 3.5) {\n"           /* gloss: the sun's highlight, the sky at a glance */
    "    float3 V0 = float3(vi0.x, vi1.x, vi2.x), V1 = float3(vi0.y, vi1.y, vi2.y), V2 = float3(vi0.z, vi1.z, vi2.z);\n"
    "    float3 n = normalize(v.wn), Vd = normalize(-v.vpos);\n"
    "    float3 L = normalize(float3(dot(V0, lightw.xyz), dot(V1, lightw.xyz), dot(V2, lightw.xyz)));\n"
    "    float3 H = normalize(L + Vd); float nh = saturate(dot(n, H)), nv = saturate(dot(n, Vd));\n"
    "    float up = dot(reflect(-Vd, n), float3(V0.y, V1.y, V2.y));\n"
    "    float3 sky = lerp(fog_color.rgb, float3(0.42, 0.6, 0.85), saturate(up));\n"
    "    c = lerp(c, sky * (0.35 + 0.65 * sun), pow(1 - nv, 4) * 0.35);\n"
    "    c += sunc.rgb * (pow(nh, 90) * 0.9 + pow(nh, 18) * 0.08) * sun * sh;\n"
    "  }\n"
    /* glass: what is behind shows through its tint; the sky mirrored as Fresnel's law gives (Schlick,
       4 % head on), the sun's sharp glint; the colour out is premultiplied, as the blend is */
    "  float alpha = 1;\n"
    "  if (v.mat > 3.5 && v.mat < 4.5) {\n"
    "    float3 V0 = float3(vi0.x, vi1.x, vi2.x), V1 = float3(vi0.y, vi1.y, vi2.y), V2 = float3(vi0.z, vi1.z, vi2.z);\n"
    "    float3 n = normalize(v.wn), Vd = normalize(-v.vpos); if (dot(n, Vd) < 0) n = -n;\n"
    "    float3 L = normalize(float3(dot(V0, lightw.xyz), dot(V1, lightw.xyz), dot(V2, lightw.xyz)));\n"
    "    float nv = saturate(dot(n, Vd)), F = 0.04 + 0.96 * pow(1 - nv, 5), nh = saturate(dot(n, normalize(L + Vd)));\n"
    "    float up = dot(reflect(-Vd, n), float3(V0.y, V1.y, V2.y));\n"
    "    float3 sky = lerp(fog_color.rgb, float3(0.42, 0.6, 0.85), saturate(up)) * (0.2 + 0.8 * sun);\n"
    "    float dk = saturate((0.28 - dot(v.alb, float3(0.3, 0.59, 0.11))) * 4);\n"   /* a darker tint lets less through: a bus's privacy glass */
    "    alpha = min(0.34 + 0.55 * dk + 0.6 * F, 0.97);\n"
    "    c = c * (0.34 + 0.55 * dk) + sky * (0.05 + 0.85 * F) + sunc.rgb * pow(nh, 600) * 4 * sun * sh;\n"
    "  }\n"
    "  if (v.mat > 6.5) { c = v.mat > 7.5 ? float3(0, 0, 0) : v.alb; alpha = 0; }\n"   /* glow: its colour added to what is behind (the blend is premultiplied) */
    "  if (v.mat < 6.5) c = graded(c);\n"
    "  if (hdr.w > 0.5) c *= (v.mat > 1.5 && v.mat < 2.5) || v.mat > 6.5 ? hdr.y : pow(max(hdr.x, 1e-3), 1 / 2.2);\n"   /* glows; the rest */
    "  float bank = 0;\n"                            /* the fog banks: how deep in one, thin near the eye */
    "  [unroll] for (int b = 0; b < 6; b++) { float4 r = fbank[b];\n"
    "    bank = max(bank, min(min(v.wpos.x - r.x, r.z - v.wpos.x), min(v.wpos.z - r.y, r.w - v.wpos.z))); }\n"
    "  bank = saturate(bank / fbramp.x) * saturate((v.fog - 60) / 160);\n"
    "  float3 fc = fogt.w > 0 ? lerp(fogt.rgb, fog_color.rgb, saturate(v.pos.y * inv_size.y / fogt.w)) : fog_color.rgb;\n"   /* the sky behind */
    "  float air = haze.x > 0 ? min(1 - exp(-max(v.fog, 0) * haze.x), haze.y) : 0;\n"   /* the air between (g3d_haze) */
    "  return float4(lerp(c, fc * alpha, max(max(saturate((v.fog - fog_s) / (fog_e - fog_s)), air), bank)), alpha); }\n"
    /* final pass: the render texture stretched over the window */
    "struct BO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "BO vsblit(uint id : SV_VertexID) { BO o; float2 uv = float2((id << 1) & 2, id & 2); o.uv = uv;\n"
    "  o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
    "float4 psblit(BO v) : SV_Target { return float4(atlas.Sample(pt, v.uv).rgb, 1); }\n"
    /* the scene's light to the screen's: as it is up to 0.85, then rolled off towards white; the bloom added first */
    "float4 pstone(BO v) : SV_Target { float3 c = atlas.Load(int3(v.pos.xy, 0)).rgb;\n"
    "  if (hdr.z > 0) c += screen.Sample(lin2, v.uv).rgb * hdr.z;\n"
    "  float m = max(max(c.r, c.g), max(c.b, 1e-4)), sm = m > 0.85 ? 0.85 + 0.15 * (1 - exp(-(m - 0.85) / 0.15)) : m;\n"
    "  float3 y = c > 0.85 ? 0.85 + 0.15 * (1 - exp(-(c - 0.85) / 0.15)) : c;\n"   /* mostly its hue kept, a little */
    "  return float4(saturate(lerp(c * (sm / m), y, 0.3)), 1); }\n"                  /* paler, as a light is */
    /* the bloom: what is brighter than white, halved again and again (four taps, each between four texels),
       then each level spread into the one above it */
    "float3 taps4(float2 uv, float k) { float w, h; atlas.GetDimensions(w, h); float2 t = float2(k / w, k / h);\n"
    "  return (atlas.Sample(lin2, uv - t).rgb + atlas.Sample(lin2, uv + t).rgb + atlas.Sample(lin2, uv + float2(t.x, -t.y)).rgb\n"
    "        + atlas.Sample(lin2, uv + float2(-t.x, t.y)).rgb) * 0.25; }\n"
    "float4 psbright(BO v) : SV_Target { return float4(max(taps4(v.uv, 1) - 1, 0), 1); }\n"
    "float4 psdown(BO v) : SV_Target { return float4(taps4(v.uv, 1), 1); }\n"
    "float4 psup(BO v) : SV_Target { return float4(taps4(v.uv, 0.5), 0); }\n"
    /* the glass's blur: nine taps one way (five reads between texels), twice each way */
    "float3 blur9(float2 uv, float2 d) { float w, h; atlas.GetDimensions(w, h); d *= 1.6 / float2(w, h);\n"
    "  return atlas.Sample(lin2, uv).rgb * 0.2270 + (atlas.Sample(lin2, uv + d * 1.3846).rgb + atlas.Sample(lin2, uv - d * 1.3846).rgb) * 0.3162\n"
    "       + (atlas.Sample(lin2, uv + d * 3.2308).rgb + atlas.Sample(lin2, uv - d * 3.2308).rgb) * 0.0703; }\n"
    "float4 psblurh(BO v) : SV_Target { return float4(blur9(v.uv, float2(1, 0)), 1); }\n"
    "float4 psblurv(BO v) : SV_Target { return float4(blur9(v.uv, float2(0, 1)), 1); }\n"
    /* the multisampled depth made plain for the sea to read: the nearest of the samples (depth is reversed) */
    "float psdepth(BO v) : SV_Target { int2 p = int2(v.pos.xy); uint w, h, n; msdepth.GetDimensions(w, h, n); float d = 0;\n"
    "  [loop] for (uint i = 0; i < n; i++) d = max(d, msdepth.Load(p, i)); return d; }\n";

/* ---------------------------------------------------------------- state */
typedef HRESULT (WINAPI *CreateDeviceFn)(void *, u32, HANDLE, u32, const u32 *, u32, u32, const SwapDesc *,
                                         void **, void **, u32 *, void **);
typedef HRESULT (WINAPI *CompileFn)(const void *, usize, const char *, const void *, void *, const char *,
                                    const char *, u32, u32, void **, void **);

int tough_gpu, tough_gpu_ready;
const char *tough_gpu_name = "CPU";

static void *dev, *ctx, *swap, *back_rtv;
static int back_w, back_h, tearing;
static void *rt_tex, *rt_rtv, *rt_srv, *depth_tex, *depth_dsv, *stage_tex;
static void *depth_srv, *depth_ro, *scene_tex, *scene_srv, *depth_nowrite;   /* the sea's look back into the frame */
static int water_pass, glass_pass, water_depth, water_once;
static void *depth_water;   /* the sea's colour where its depth (written just before) is the nearest */
/* Multisampling: the frame is drawn into a 4x target (edges smooth, thin lines whole), resolved into
 * rt_tex for the sea's look back, for the window and for a readback. cur_*: the targets drawn into now. */
int tough_msaa = 4;
static u32 feature_level;
static int msaa_best = 1;                            /* the most samples both the colour and the depth formats take */
static void *ms_tex, *ms_rtv, *ms_depth, *ms_dsv, *ms_ro, *ms_dsrv, *rdepth_tex, *rdepth_rtv, *rdepth_srv, *psdepth;
static void *cur_rtv, *cur_dsv, *cur_ro, *cur_dsrv;
static int ms_on, ms_pending;
/* the scene beyond white: drawn into hdr_tex (or the 4x target in its format), to rt_tex at the end of the 3D */
static void *hdr_tex, *hdr_rtv, *hdr_srv, *bl_tex[4], *bl_rtv[4], *bl_srv[4], *pstone, *psbright, *psdown, *psup;
/* the glass's backdrop: the frame copied (full), halved, quartered and blurred (two of a quarter) */
static void *bd_tex[4], *bd_rtv[4], *bd_srv[4], *psblurh, *psblurv, *cb_glass;
static int bd_w, bd_h;
static int hdr_on, hdr_want, scene_done, bl_w[4], bl_h[4];
static u32 scene_fmt = FMT_BGRA8;
static int rt_w, rt_h;
static void *vs2d, *ps2d, *vs3d, *ps3d, *vsblit, *psblit, *layout2d, *layout3d;
static void *cbuf, *quad_vb, *inst_vb;
static void *bound_vb, *bound_tex;                   /* what the mesh draws last bound (0: unknown) */
static usize quad_cap, inst_cap;
static void *blend_premul, *depth_on, *depth_off, *raster_2d, *raster_3d, *raster_wire, *sampler, *sampler_aniso;
int tough_wireframe, gpu_draw_calls;
static int draws_now;                                /* this frame's draw calls, so far */
static void *atlas_tex, *atlas_srv, *screen_tex, *screen_srv;
static void *lg_buf[3], *lg_srv[3];                  /* the light grid: lights, cells, indices (t8..t10) */
static int lg_ok = -1;
static void *shadow_tex, *shadow_dsv, *shadow_srv, *shadow_vs[2], *shadow_raster, *shadow_depth, *shadow_cmp;
static int shadow_casc = -1;                         /* the cascade being drawn, -1 for the frame itself */
int tough_shadow_size = 2048;
static int shadow_made;                              /* the size the shadow map was made at */
static void *sampler_smooth;                         /* bilinear, for a frame drawn smaller than the window */
static int screen_w, screen_h, atlas_x, atlas_y, atlas_row;
static int atlas_gen = 1, atlas_over;                /* which filling of the atlas this is; 1: it ran out in this frame */
static int mode;                                     /* 0 none, 2 = 2D state bound, 3 = 3D state bound */
#define ATLAS 4096

static void *compile(CompileFn fn, const char *entry, const char *target) {
    void *code = 0, *err = 0;
    if (fn(shader_src, sizeof shader_src - 1, "tough", 0, 0, entry, target, 1 << 15, 0, &code, &err) < 0) {
        RELEASE(err);
        return 0;
    }
    RELEASE(err);
    return code;
}
static const void *blob_ptr(void *b) { return M(b, BLOB_Ptr, const void *)(b); }
static usize blob_size(void *b) { return M(b, BLOB_Size, usize)(b); }

/* ---------------------------------------------------------------- the shaders' code
 * Compiled on every core at once (D3DCompile takes a while), and kept in tough-shaders.cache next to
 * the program: the next start with the same shader source reads them from there. A file that does not
 * match (another source, another engine) is simply made again. */
enum { SH_VS2D, SH_PS2D, SH_VS3D, SH_PS3D, SH_VSB, SH_PSB, SH_VSS0, SH_VSS1, SH_PSD, SH_PST, SH_PSBR, SH_PSDN, SH_PSUP, SH_PSBH, SH_PSBV, SHADERS };
static const char *const sh_entry[SHADERS] = {"vs2d", "ps2d", "vs3d", "ps3d", "vsblit", "psblit", "vsshadow0", "vsshadow1", "psdepth", "pstone", "psbright", "psdown", "psup", "psblurh", "psblurv"};
static const char *const sh_target[SHADERS] = {"vs_4_0", "ps_4_0", "vs_4_0", "ps_4_0", "vs_4_0", "ps_4_0", "vs_4_0", "vs_4_0", "ps_4_1", "ps_4_0", "ps_4_0", "ps_4_0", "ps_4_0", "ps_4_0", "ps_4_0"};
typedef struct { const void *code; usize size; void *blob; } ShaderCode;
static ShaderCode sh[SHADERS];
static CompileFn sh_fn;
static u8 *sh_file;
static usize sh_file_size;
#define SH_MAGIC 0x31435354u                         /* "TSC1" */

static void compile_job(void *ctx, int i) {
    (void)ctx;
    void *b = compile(sh_fn, sh_entry[i], sh_target[i]);
    if (b) { sh[i].blob = b; sh[i].code = blob_ptr(b); sh[i].size = blob_size(b); }
}

static u64 shader_hash(void) {                       /* FNV-1a of the source */
    u64 h = 1469598103934665603ULL;
    for (usize i = 0; i < sizeof shader_src - 1; i++) h = (h ^ (u8)shader_src[i]) * 1099511628211ULL;
    return h;
}

static int shaders_from_cache(u64 hash) {
    sh_file = plat_read_file("tough-shaders.cache", &sh_file_size);
    if (!sh_file) return 0;
    usize at = 16;
    int ok = sh_file_size >= 16 && *(u32 *)sh_file == SH_MAGIC && *(u32 *)(sh_file + 4) == SHADERS && *(u64 *)(sh_file + 8) == hash;
    for (int i = 0; i < SHADERS && ok; i++) {
        u32 n = at + 4 <= sh_file_size ? *(u32 *)(sh_file + at) : 0xFFFFFFFFu;
        at += 4;
        if (n == 0xFFFFFFFFu || at + n > sh_file_size) { ok = 0; break; }
        sh[i].code = n ? sh_file + at : 0;
        sh[i].size = n;
        at += n;
    }
    if (!ok) {
        plat_free(sh_file, sh_file_size + 1);
        sh_file = 0;
        mem_set(sh, 0, sizeof sh);
    }
    return ok;
}

static void shaders_to_cache(u64 hash) {
    usize total = 16;
    for (int i = 0; i < SHADERS; i++) total += 4 + sh[i].size;
    u8 *b = plat_alloc(total);
    if (!b) return;
    *(u32 *)b = SH_MAGIC;
    *(u32 *)(b + 4) = SHADERS;
    *(u64 *)(b + 8) = hash;
    usize at = 16;
    for (int i = 0; i < SHADERS; i++) {
        *(u32 *)(b + at) = (u32)sh[i].size;
        at += 4;
        if (sh[i].size) mem_copy(b + at, sh[i].code, sh[i].size);
        at += sh[i].size;
    }
    plat_write_file(plat_beside_exe("tough-shaders.cache"), b, total);   /* where it cannot be written: compiled each time */
    plat_free(b, total);
}

static void *make_buffer(usize bytes, u32 bind, u32 usage, const void *init) {
    BufDesc d = {(u32)bytes, usage, bind, usage == USAGE_DYNAMIC ? CPU_WRITE : 0, 0, 0};
    SubData sd = {init, 0, 0};
    void *b = 0;
    M(dev, DEV_CreateBuffer, HRESULT, const BufDesc *, const SubData *, void **)(dev, &d, init ? &sd : 0, &b);
    return b;
}

static void *make_texture(int w, int h, u32 fmt, u32 bind, u32 usage) {
    TexDesc d = {(u32)w, (u32)h, 1, 1, fmt, 1, 0, usage, bind, usage == USAGE_STAGING ? CPU_READ : 0, 0};
    void *t = 0;
    M(dev, DEV_CreateTexture2D, HRESULT, const TexDesc *, const void *, void **)(dev, &d, 0, &t);
    return t;
}

static void *make_srv(void *res) {
    void *v = 0;
    M(dev, DEV_CreateSRV, HRESULT, void *, const void *, void **)(dev, res, 0, &v);
    return v;
}

static void *make_rtv(void *res) {
    void *v = 0;
    M(dev, DEV_CreateRTV, HRESULT, void *, const void *, void **)(dev, res, 0, &v);
    return v;
}

/* The strongest graphics card: of the adapters DXGI lists (dxgi.dll, part of Windows), the one with the
 * most memory of its own - on a laptop with two, the discrete one, where the system would give the one
 * driving the screen. 0 (the system's choice) when there is no list; --defaultgpu asks for that too. */
static char gpu_name[128];
static void *pick_adapter(void) {
    HANDLE dxgi = plat_has_arg("--defaultgpu") ? 0 : LoadLibraryA("dxgi.dll");
    typedef HRESULT (WINAPI *FactoryFn)(const GUID *, void **);
    FactoryFn make = dxgi ? (FactoryFn)GetProcAddress(dxgi, "CreateDXGIFactory1") : 0;
    void *factory = 0, *best = 0;
    usize most = 0;
    if (!make || make(&IID_Factory1, &factory) < 0 || !factory) return 0;
    for (u32 i = 0; i < 16; i++) {
        void *a = 0;
        if (M(factory, 12 /* EnumAdapters1 */, HRESULT, u32, void **)(factory, i, &a) < 0 || !a) break;
        AdapterDesc1 d;
        mem_set(&d, 0, sizeof d);
        if (M(a, 10 /* GetDesc1 */, HRESULT, AdapterDesc1 *)(a, &d) >= 0 && !(d.flags & 2 /* SOFTWARE */) && (!best || d.video > most)) {
            RELEASE(best);
            best = a;
            most = d.video;
            int k = 0;
            for (; k < 127 && d.name[k]; k++) gpu_name[k] = d.name[k] < 128 ? (char)d.name[k] : '?';
            gpu_name[k] = 0;
        } else RELEASE(a);
    }
    RELEASE(factory);
    return best;
}

int gpu_init(void *window) {
    HANDLE d3d = LoadLibraryA("d3d11.dll"), comp = LoadLibraryA("d3dcompiler_47.dll");
    if (!d3d || !comp) return 0;
    CreateDeviceFn create = (CreateDeviceFn)GetProcAddress(d3d, "D3D11CreateDeviceAndSwapChain");
    CompileFn compile_fn = (CompileFn)GetProcAddress(comp, "D3DCompile");
    if (!create || !compile_fn) return 0;
    SwapDesc sd = {{0, 0, 0, 0, FMT_BGRA8, 0, 0}, 1, 0, 0x20, 2, window, 1, 4 /* FLIP_DISCARD */, 2048 /* TEARING */};
    u32 level = 0;
    void *adapter = pick_adapter();
    int made = 0;
    for (int tries = 0; tries < 4 && !made; tries++) {   /* the card picked, then the system's; with tearing, then without */
        void *a = tries < 2 ? adapter : 0;
        if (tries < 2 && !adapter) continue;
        tearing = !(tries & 1);
        sd.flags = tearing ? 2048 : 0;               /* older Windows: no tearing support */
        made = create(a, a ? 0 /* UNKNOWN: the adapter's */ : 1 /* HARDWARE */, 0, 0x20, 0, 0, 7, &sd, &swap, &dev, &level, &ctx) >= 0;
        if (!made && tries == 1) gpu_name[0] = 0;
    }
    RELEASE(adapter);
    if (!made) return 0;
    if (level < 0xa000) return 0;                    /* needs Direct3D 10-class hardware (shader model 4) */
    feature_level = level;

    u64 hash = shader_hash();
    if (!shaders_from_cache(hash)) {
        sh_fn = compile_fn;
        tough_parallel(compile_job, 0, SHADERS);     /* the pool is up before the window */
        int all = 1;
        for (int i = 0; i < SHADERS; i++) all &= sh[i].code != 0;
        if (all) shaders_to_cache(hash);
    }
    int ok = sh[SH_VS2D].code && sh[SH_PS2D].code && sh[SH_VS3D].code && sh[SH_PS3D].code && sh[SH_VSB].code && sh[SH_PSB].code;
#define SHADER(slot, i, out) if (sh[i].code) M(dev, slot, HRESULT, const void *, usize, void *, void **)(dev, sh[i].code, sh[i].size, 0, &out)
    if (ok) {
        SHADER(DEV_CreateVS, SH_VS2D, vs2d);
        SHADER(DEV_CreatePS, SH_PS2D, ps2d);
        SHADER(DEV_CreateVS, SH_VS3D, vs3d);
        SHADER(DEV_CreatePS, SH_PS3D, ps3d);
        SHADER(DEV_CreateVS, SH_VSB, vsblit);
        SHADER(DEV_CreatePS, SH_PSB, psblit);
        SHADER(DEV_CreateVS, SH_VSS0, shadow_vs[0]);
        SHADER(DEV_CreateVS, SH_VSS1, shadow_vs[1]);
        if (level >= 0xa100) SHADER(DEV_CreatePS, SH_PSD, psdepth);
        SHADER(DEV_CreatePS, SH_PST, pstone);
        SHADER(DEV_CreatePS, SH_PSBR, psbright);
        SHADER(DEV_CreatePS, SH_PSDN, psdown);
        SHADER(DEV_CreatePS, SH_PSUP, psup);   /* reading multisampled depth: 10.1 */
        SHADER(DEV_CreatePS, SH_PSBH, psblurh);
        SHADER(DEV_CreatePS, SH_PSBV, psblurv);
    }
#undef SHADER
    InputElem e2[5] = {{"POSITION", 0, FMT_RG32F, 0, 0, 0, 0}, {"TEXCOORD", 0, FMT_RG32F, 0, 8, 0, 0},
                       {"TEXCOORD", 1, FMT_RGBA32F, 0, 16, 0, 0}, {"COLOR", 0, FMT_RGBA8, 0, 32, 0, 0},
                       {"MODE", 0, FMT_R32U, 0, 36, 0, 0}};
    InputElem e3[12] = {{"POSITION", 0, FMT_RGB32F, 0, 0, 0, 0}, {"NORMAL", 0, FMT_RGB32F, 0, 12, 0, 0},
                        {"COLOR", 0, FMT_RGBA8, 0, 24, 0, 0}, {"TEXCOORD", 0, FMT_RG32F, 0, 28, 0, 0},
                        {"AXES", 0, FMT_R32U, 0, 36, 0, 0},
                        {"INST", 0, FMT_RGBA32F, 1, 0, 1, 1}, {"INST", 1, FMT_RGBA32F, 1, 16, 1, 1},
                        {"INST", 2, FMT_RGBA32F, 1, 32, 1, 1}, {"INST", 3, FMT_RGBA32F, 1, 48, 1, 1},
                        {"INST", 4, FMT_RGBA32F, 1, 64, 1, 1}, {"INST", 5, FMT_RGBA32F, 1, 80, 1, 1},
                        {"INST", 6, FMT_RGBA32F, 1, 96, 1, 1}};
    if (ok) {
        M(dev, DEV_CreateInputLayout, HRESULT, const InputElem *, u32, const void *, usize, void **)
            (dev, e2, 5, sh[SH_VS2D].code, sh[SH_VS2D].size, &layout2d);
        M(dev, DEV_CreateInputLayout, HRESULT, const InputElem *, u32, const void *, usize, void **)
            (dev, e3, 12, sh[SH_VS3D].code, sh[SH_VS3D].size, &layout3d);
    }
    for (int i = 0; i < SHADERS; i++) RELEASE(sh[i].blob);
    if (sh_file) plat_free(sh_file, sh_file_size + 1);
    sh_file = 0;
    mem_set(sh, 0, sizeof sh);
    if (!vs2d || !ps2d || !vs3d || !ps3d || !vsblit || !psblit || !layout2d || !layout3d) return 0;

    cbuf = make_buffer(sizeof(GpuParams), BIND_CB, USAGE_DYNAMIC, 0);
    cb_glass = make_buffer(16, BIND_CB, USAGE_DYNAMIC, 0);
    /* premultiplied alpha everywhere: opaque output has alpha 1, shadows are black with alpha */
    BlendDesc bd = {0};
    bd.rt[0] = (TargetBlend){1, 2 /* ONE */, 6 /* INV_SRC_ALPHA */, 1, 2, 6, 1, 0xF};
    M(dev, DEV_CreateBlend, HRESULT, const BlendDesc *, void **)(dev, &bd, &blend_premul);
    DepthDesc dd = {1, 1, 5 /* GREATER: reversed depth */, 0, 0xFF, 0xFF, {1, 1, 1, 8}, {1, 1, 1, 8}};
    M(dev, DEV_CreateDepth, HRESULT, const DepthDesc *, void **)(dev, &dd, &depth_on);
    dd.write = 0;
    M(dev, DEV_CreateDepth, HRESULT, const DepthDesc *, void **)(dev, &dd, &depth_nowrite);
    dd.func = 7;                                     /* GREATER_EQUAL */
    M(dev, DEV_CreateDepth, HRESULT, const DepthDesc *, void **)(dev, &dd, &depth_water);
    dd.func = 5;
    dd.write = 1;
    dd.depth = 0;
    dd.write = 0;
    M(dev, DEV_CreateDepth, HRESULT, const DepthDesc *, void **)(dev, &dd, &depth_off);
    RasterDesc rd = {3 /* SOLID */, 1 /* NONE */, 0, 0, 0, 0, 1, 0, 1 /* multisample */, 0};
    M(dev, DEV_CreateRaster, HRESULT, const RasterDesc *, void **)(dev, &rd, &raster_2d);
    rd.cull = 3;                                     /* BACK; our front faces are clockwise on screen */
    M(dev, DEV_CreateRaster, HRESULT, const RasterDesc *, void **)(dev, &rd, &raster_3d);
    RasterDesc wd = {2 /* WIREFRAME */, 1 /* NONE */, 0, 0, 0, 0, 1, 0, 1, 1};
    M(dev, DEV_CreateRaster, HRESULT, const RasterDesc *, void **)(dev, &wd, &raster_wire);
    SamplerDesc smp = {0 /* POINT */, 3, 3, 3, 0, 1, 8, {0, 0, 0, 0}, 0, 3.4e38f};
    M(dev, DEV_CreateSampler, HRESULT, const SamplerDesc *, void **)(dev, &smp, &sampler);
    SamplerDesc an = {0x55 /* ANISOTROPIC */, 1, 1, 1, 0, 8, 8, {0, 0, 0, 0}, 0, 3.4e38f};   /* WRAP */
    M(dev, DEV_CreateSampler, HRESULT, const SamplerDesc *, void **)(dev, &an, &sampler_aniso);
    atlas_tex = make_texture(ATLAS, ATLAS, FMT_BGRA8, BIND_SRV, USAGE_DEFAULT);
    atlas_srv = atlas_tex ? make_srv(atlas_tex) : 0;
    if (!cbuf || !blend_premul || !depth_on || !depth_off || !raster_2d || !raster_3d || !sampler || !sampler_aniso ||
        !atlas_srv) return 0;
    SamplerDesc lin = {0x15 /* MIN_MAG_MIP_LINEAR */, 3, 3, 3, 0, 1, 8, {0, 0, 0, 0}, 0, 3.4e38f};   /* CLAMP */
    M(dev, DEV_CreateSampler, HRESULT, const SamplerDesc *, void **)(dev, &lin, &sampler_smooth);
    if (psdepth && feature_level >= 0xa100)          /* smooth edges: as many samples as both formats take */
        for (u32 n = 2; n <= 8; n *= 2) {
            u32 qc = 0, qd = 0;
            M(dev, DEV_CheckMSQuality, HRESULT, u32, u32, u32 *)(dev, FMT_BGRA8, n, &qc);
            M(dev, DEV_CheckMSQuality, HRESULT, u32, u32, u32 *)(dev, 41 /* R32_FLOAT */, n, &qd);
            if (qc && qd) msaa_best = (int)n;
        }
    RasterDesc rs = {3, 1 /* NONE */, 0, 0, 0, 2.5f, 0 /* no depth clip */, 0, 0, 0};
    M(dev, DEV_CreateRaster, HRESULT, const RasterDesc *, void **)(dev, &rs, &shadow_raster);
    DepthDesc sdd = {1, 1, 2 /* LESS */, 0, 0xFF, 0xFF, {1, 1, 1, 8}, {1, 1, 1, 8}};
    M(dev, DEV_CreateDepth, HRESULT, const DepthDesc *, void **)(dev, &sdd, &shadow_depth);
    SamplerDesc cs = {0x94 /* COMPARISON_MIN_MAG_LINEAR_MIP_POINT */, 4, 4, 4, 0, 1, 4 /* LESS_EQUAL */, {1, 1, 1, 1}, 0, 3.4e38f};
    M(dev, DEV_CreateSampler, HRESULT, const SamplerDesc *, void **)(dev, &cs, &shadow_cmp);
    tough_gpu_name = gpu_name[0] ? gpu_name : "GPU D3D11";
    return 1;
}

/* ---------------------------------------------------------------- GPU timing
 * tough_gpu_profile: timestamps between the passes of a frame, read back PROF_FRAMES frames later (by
 * then the GPU has long finished them); tough_gpu_ms[i] is the smoothed time up to mark i from the mark
 * before it. */
int tough_gpu_profile;
f32 tough_gpu_ms[GPU_MARKS];
#define PROF_FRAMES 4
static void *prof_dis[PROF_FRAMES], *prof_ts[PROF_FRAMES][GPU_MARKS];
static u32 prof_used[PROF_FRAMES];
static int prof_frame, prof_open;

static void *make_query(u32 kind) {
    u32 qd[2] = {kind, 0};
    void *q = 0;
    M(dev, DEV_CreateQuery, HRESULT, const u32 *, void **)(dev, qd, &q);
    return q;
}

void gpu_mark(int id) {
    if (!prof_open || id < 0 || id >= GPU_MARKS) return;
    int f = prof_frame % PROF_FRAMES;
    if (!prof_ts[f][id]) prof_ts[f][id] = make_query(2 /* TIMESTAMP */);
    if (!prof_ts[f][id]) return;
    M(ctx, CTX_End, void, void *)(ctx, prof_ts[f][id]);
    prof_used[f] |= 1u << id;
}

/* the results of the frame whose queries are about to be used again */
static void prof_collect(int f) {
    if (!prof_used[f] || !prof_dis[f]) return;
    struct { u64 freq; i32 disjoint; } dj = {0, 1};
    for (int tries = 0; tries < 100000; tries++)
        if (M(ctx, CTX_GetData, HRESULT, void *, void *, u32, u32)(ctx, prof_dis[f], &dj, sizeof dj, 0) == 0) break;
    u64 t[GPU_MARKS] = {0};
    int ok = !dj.disjoint && dj.freq;
    for (int i = 0; i < GPU_MARKS && ok; i++)
        if (prof_used[f] >> i & 1)
            while (M(ctx, CTX_GetData, HRESULT, void *, void *, u32, u32)(ctx, prof_ts[f][i], &t[i], 8, 0) != 0) {}
    if (ok) {
        int prev = -1;
        for (int i = 0; i < GPU_MARKS; i++) {
            if (!(prof_used[f] >> i & 1)) continue;
            if (prev >= 0) {
                f32 ms = (f32)(t[i] - t[prev]) * 1000.0f / (f32)dj.freq;
                tough_gpu_ms[i] += (ms - tough_gpu_ms[i]) / 16;
            }
            prev = i;
        }
    }
    prof_used[f] = 0;
}

static void prof_begin(void) {
    prof_open = 0;
    if (!tough_gpu_profile) return;
    int f = prof_frame % PROF_FRAMES;
    prof_collect(f);
    if (!prof_dis[f]) prof_dis[f] = make_query(3 /* TIMESTAMP_DISJOINT */);
    if (!prof_dis[f]) return;
    M(ctx, CTX_Begin, void, void *)(ctx, prof_dis[f]);
    prof_open = 1;
    gpu_mark(0);
}

static void prof_end(void) {
    if (!prof_open) return;
    gpu_mark(GPU_MARKS - 1);
    M(ctx, CTX_End, void, void *)(ctx, prof_dis[prof_frame % PROF_FRAMES]);
    prof_open = 0;
    prof_frame++;
}

/* ---------------------------------------------------------------- frame */

int gpu_msaa_max(void) { return msaa_best; }

/* the shadow map: two cascades side by side, depth only, read back with a comparing sampler; made again
 * when tough_shadow_size changes */
static void ensure_shadow_map(void) {
    int size = tough_shadow_size <= 1024 ? 1024 : tough_shadow_size >= 4096 ? 4096 : 2048;
    if (shadow_made == size) return;
    RELEASE(shadow_srv); RELEASE(shadow_dsv); RELEASE(shadow_tex);
    shadow_made = size;
    TexDesc sd_ = {(u32)size * 2, (u32)size, 1, 1, 39 /* R32_TYPELESS */, 1, 0, USAGE_DEFAULT, BIND_DS | BIND_SRV, 0, 0};
    M(dev, DEV_CreateTexture2D, HRESULT, const TexDesc *, const void *, void **)(dev, &sd_, 0, &shadow_tex);
    if (shadow_tex) {
        u32 dsv[6] = {40 /* D32_FLOAT */, 3 /* TEXTURE2D */, 0, 0, 0, 0}, srv[6] = {41 /* R32_FLOAT */, 4 /* TEXTURE2D */, 0, 1, 0, 0};
        M(dev, DEV_CreateDSV, HRESULT, void *, const void *, void **)(dev, shadow_tex, dsv, &shadow_dsv);
        M(dev, DEV_CreateSRV, HRESULT, void *, const void *, void **)(dev, shadow_tex, srv, &shadow_srv);
    }
}

static void ensure_target(int w, int h) {
    if (rt_tex && w == rt_w && h == rt_h) return;
    RELEASE(rt_srv); RELEASE(rt_rtv); RELEASE(rt_tex); RELEASE(depth_dsv); RELEASE(depth_tex); RELEASE(stage_tex);
    RELEASE(depth_srv); RELEASE(depth_ro); RELEASE(scene_srv); RELEASE(scene_tex);
    RELEASE(hdr_srv); RELEASE(hdr_rtv); RELEASE(hdr_tex);
    for (int i = 0; i < 4; i++) { RELEASE(bl_srv[i]); RELEASE(bl_rtv[i]); RELEASE(bl_tex[i]); }
    hdr_on = 0;
    scene_fmt = FMT_BGRA8;
    if (hdr_want && pstone && psbright && psdown && psup) {
        hdr_tex = make_texture(w, h, 10 /* R16G16B16A16_FLOAT */, BIND_RT | BIND_SRV, USAGE_DEFAULT);
        if (hdr_tex) { hdr_rtv = make_rtv(hdr_tex); hdr_srv = make_srv(hdr_tex); }
        hdr_on = hdr_rtv && hdr_srv;
        if (hdr_on) scene_fmt = 10;
        for (int i = 0; hdr_on && i < 4; i++) {
            bl_w[i] = w >> (i + 1); bl_h[i] = h >> (i + 1);
            if (bl_w[i] < 1) bl_w[i] = 1;
            if (bl_h[i] < 1) bl_h[i] = 1;
            bl_tex[i] = make_texture(bl_w[i], bl_h[i], 10, BIND_RT | BIND_SRV, USAGE_DEFAULT);
            if (bl_tex[i]) { bl_rtv[i] = make_rtv(bl_tex[i]); bl_srv[i] = make_srv(bl_tex[i]); }
        }
    }
    rt_w = w;
    rt_h = h;
    rt_tex = make_texture(w, h, FMT_BGRA8, BIND_RT | BIND_SRV, USAGE_DEFAULT);
    rt_rtv = make_rtv(rt_tex);
    rt_srv = make_srv(rt_tex);
    depth_tex = make_texture(w, h, 39 /* R32_TYPELESS */, BIND_DS | BIND_SRV, USAGE_DEFAULT);   /* depth, readable */
    if (depth_tex) {
        u32 dsv[6] = {40 /* D32_FLOAT */, 3 /* TEXTURE2D */, 0, 0, 0, 0}, ro[6] = {40, 3, 1 /* READ_ONLY_DEPTH */, 0, 0, 0};
        u32 srv[6] = {41 /* R32_FLOAT */, 4 /* TEXTURE2D */, 0, 1, 0, 0};
        M(dev, DEV_CreateDSV, HRESULT, void *, const void *, void **)(dev, depth_tex, dsv, &depth_dsv);
        M(dev, DEV_CreateDSV, HRESULT, void *, const void *, void **)(dev, depth_tex, ro, &depth_ro);
        M(dev, DEV_CreateSRV, HRESULT, void *, const void *, void **)(dev, depth_tex, srv, &depth_srv);
    }
    scene_tex = make_texture(w, h, scene_fmt, BIND_SRV, USAGE_DEFAULT);
    scene_srv = scene_tex ? make_srv(scene_tex) : 0;
    /* the 4x targets, when the hardware has them (and reads multisampled depth back: 10.1) */
    RELEASE(ms_rtv); RELEASE(ms_tex); RELEASE(ms_dsv); RELEASE(ms_ro); RELEASE(ms_dsrv); RELEASE(ms_depth);
    RELEASE(rdepth_srv); RELEASE(rdepth_rtv); RELEASE(rdepth_tex);
    ms_on = 0;
    u32 samples = 1;                                 /* the most asked for that the hardware takes: 8, 4, 2 */
    while (samples * 2 <= (u32)tough_msaa && samples * 2 <= (u32)msaa_best) samples *= 2;
    if (samples > 1 && hdr_on) {                     /* 4x in the float format, if the hardware takes it */
        u32 q = 0;
        M(dev, DEV_CheckMSQuality, HRESULT, u32, u32, u32 *)(dev, scene_fmt, samples, &q);
        if (!q) samples = 1;
    }
    if (samples > 1) {
        TexDesc c = {(u32)w, (u32)h, 1, 1, scene_fmt, samples, 0, USAGE_DEFAULT, BIND_RT, 0, 0};
        TexDesc d = {(u32)w, (u32)h, 1, 1, 39 /* R32_TYPELESS */, samples, 0, USAGE_DEFAULT, BIND_DS | BIND_SRV, 0, 0};
        M(dev, DEV_CreateTexture2D, HRESULT, const TexDesc *, const void *, void **)(dev, &c, 0, &ms_tex);
        M(dev, DEV_CreateTexture2D, HRESULT, const TexDesc *, const void *, void **)(dev, &d, 0, &ms_depth);
        if (ms_tex) ms_rtv = make_rtv(ms_tex);
        if (ms_depth) {
            u32 dsv[6] = {40, 5 /* TEXTURE2DMS */, 0, 0, 0, 0}, ro[6] = {40, 5, 1 /* READ_ONLY_DEPTH */, 0, 0, 0};
            u32 srv[6] = {41, 6 /* TEXTURE2DMS */, 0, 0, 0, 0};
            M(dev, DEV_CreateDSV, HRESULT, void *, const void *, void **)(dev, ms_depth, dsv, &ms_dsv);
            M(dev, DEV_CreateDSV, HRESULT, void *, const void *, void **)(dev, ms_depth, ro, &ms_ro);
            M(dev, DEV_CreateSRV, HRESULT, void *, const void *, void **)(dev, ms_depth, srv, &ms_dsrv);
        }
        rdepth_tex = make_texture(w, h, 41 /* R32_FLOAT */, BIND_RT | BIND_SRV, USAGE_DEFAULT);
        if (rdepth_tex) { rdepth_rtv = make_rtv(rdepth_tex); rdepth_srv = make_srv(rdepth_tex); }
        ms_on = ms_rtv && ms_dsv && ms_ro && ms_dsrv && rdepth_rtv && rdepth_srv;
    }
    cur_rtv = ms_on ? ms_rtv : hdr_on ? hdr_rtv : rt_rtv;
    cur_dsv = ms_on ? ms_dsv : depth_dsv;
    cur_ro = ms_on ? ms_ro : depth_ro;
    cur_dsrv = ms_on ? rdepth_srv : depth_srv;
}

static void fs_pass(void *rtv, int w, int h, void *ps, void *src0, void *src1, int add) {   /* a full-screen pass */
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &rtv, 0);
    Viewport vp = {0, 0, (f32)w, (f32)h, 0, 1};
    M(ctx, CTX_RSSetViewports, void, u32, const Viewport *)(ctx, 1, &vp);
    M(ctx, CTX_IASetLayout, void, void *)(ctx, 0);
    M(ctx, CTX_VSSetShader, void, void *, void *const *, u32)(ctx, vsblit, 0, 0);
    M(ctx, CTX_PSSetShader, void, void *, void *const *, u32)(ctx, ps, 0, 0);
    void *srv[2] = {src0, src1}, *none[2] = {0, 0};
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 0, 2, srv);
    M(ctx, CTX_OMSetDepth, void, void *, u32)(ctx, depth_off, 0);
    M(ctx, CTX_RSSetState, void, void *)(ctx, raster_2d);
    f32 bf[4] = {0, 0, 0, 0};
    M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, add ? blend_premul : 0, bf, 0xFFFFFFFF);
    M(ctx, CTX_Draw, void, u32, u32)(ctx, 3, 0);
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 0, 2, none);
}

static void tonemap(int full) {                      /* the float frame into rt_tex: rolled off and bloomed, or as it is */
    scene_done = 1;
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, 0);
    if (ms_on && ms_pending) M(ctx, CTX_Resolve, void, void *, u32, void *, u32, u32)(ctx, hdr_tex, 0, ms_tex, 0, scene_fmt);
    ms_pending = 0;
    int bloom = full && tough_bloom && bl_srv[3];
    if (bloom) {
        fs_pass(bl_rtv[0], bl_w[0], bl_h[0], psbright, hdr_srv, 0, 0);
        for (int i = 1; i < 4; i++) fs_pass(bl_rtv[i], bl_w[i], bl_h[i], psdown, bl_srv[i - 1], 0, 0);
        for (int i = 3; i > 0; i--) fs_pass(bl_rtv[i - 1], bl_w[i - 1], bl_h[i - 1], psup, bl_srv[i], 0, 1);
    }
    fs_pass(rt_rtv, rt_w, rt_h, full ? pstone : psblit, hdr_srv, bloom ? bl_srv[0] : 0, 0);
    f32 bf[4] = {0, 0, 0, 0};
    M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, blend_premul, bf, 0xFFFFFFFF);
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &rt_rtv, 0);   /* the 2D after the 3D: on the screen's frame */
    cur_rtv = rt_rtv;
    mode = 0;
    bound_tex = 0;
}

void gpu_scene_end(void) { if (hdr_on && !scene_done) tonemap(1); }

/* ---------------------------------------------------------------- the glass's backdrop (gfx_glass)
 * The frame as it stands, copied, made a half and a quarter of its size (four taps each) and the quarter blurred twice
 * both ways: what every glass of the frame bends and frosts. Once a frame, when gfx.c meets the first glass. */
int gpu_backdrop(void) {
    if (!psblurh || !psblurv || !psdown || !cb_glass || !rt_tex) return 0;
    if (!bd_tex[0] || bd_w != rt_w || bd_h != rt_h) {
        for (int i = 0; i < 4; i++) { RELEASE(bd_srv[i]); RELEASE(bd_rtv[i]); RELEASE(bd_tex[i]); }
        int w[4] = {rt_w, (rt_w + 1) / 2, (rt_w + 3) / 4, (rt_w + 3) / 4}, h[4] = {rt_h, (rt_h + 1) / 2, (rt_h + 3) / 4, (rt_h + 3) / 4};
        for (int i = 0; i < 4; i++) {
            bd_tex[i] = make_texture(w[i], h[i], FMT_BGRA8, (i ? BIND_RT : 0) | BIND_SRV, USAGE_DEFAULT);
            if (!bd_tex[i]) return 0;
            bd_srv[i] = make_srv(bd_tex[i]);
            if (i) bd_rtv[i] = make_rtv(bd_tex[i]);
        }
        bd_w = rt_w; bd_h = rt_h;
    }
    if (hdr_on && !scene_done) tonemap(0);           /* (2D before any 3D in a float frame: made plain first) */
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, 0);
    if (cur_rtv == ms_rtv && ms_on) M(ctx, CTX_Resolve, void, void *, u32, void *, u32, u32)(ctx, bd_tex[0], 0, ms_tex, 0, FMT_BGRA8);
    else M(ctx, CTX_CopyResource, void, void *, void *)(ctx, bd_tex[0], rt_tex);
    int qw = (rt_w + 3) / 4, qh = (rt_h + 3) / 4;
    fs_pass(bd_rtv[1], (rt_w + 1) / 2, (rt_h + 1) / 2, psdown, bd_srv[0], 0, 0);
    fs_pass(bd_rtv[2], qw, qh, psdown, bd_srv[1], 0, 0);
    for (int i = 0; i < 2; i++) {
        fs_pass(bd_rtv[3], qw, qh, psblurh, bd_srv[2], 0, 0);
        fs_pass(bd_rtv[2], qw, qh, psblurv, bd_srv[3], 0, 0);
    }
    Mapped m;
    if (M(ctx, CTX_Map, HRESULT, void *, u32, u32, u32, Mapped *)(ctx, cb_glass, 0, MAP_DISCARD, 0, &m) >= 0) {
        f32 *g = m.data;
        g[0] = gfx_glass_light[0]; g[1] = gfx_glass_light[1]; g[2] = g[3] = 0;
        M(ctx, CTX_Unmap, void, void *, u32)(ctx, cb_glass, 0);
    }
    M(ctx, CTX_PSSetCB, void, u32, u32, void *const *)(ctx, 1, 1, &cb_glass);
    void *dsv = cur_rtv == rt_rtv && (ms_on || scene_done) ? 0 : cur_dsv;   /* (after the 3D the 2D has no depth) */
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &cur_rtv, dsv);
    void *bsrv[2] = {bd_srv[2], bd_srv[1]};          /* (after the target: one still bound as a target is not read) */
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 12, 2, bsrv);
    Viewport vp = {0, 0, (f32)rt_w, (f32)rt_h, 0, 1};
    M(ctx, CTX_RSSetViewports, void, u32, const Viewport *)(ctx, 1, &vp);
    f32 bf[4] = {0, 0, 0, 0};
    M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, blend_premul, bf, 0xFFFFFFFF);
    mode = 0;
    bound_tex = 0;
    draws_now += 6;
    return 1;
}

/* the 4x frame into rt_tex, once, when it is to be shown or read (a float frame with no 3D in it: as drawn) */
static void resolve_frame(void) {
    if (hdr_on && !scene_done) { tonemap(0); return; }
    if (!ms_pending) return;
    ms_pending = 0;
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, 0);
    M(ctx, CTX_Resolve, void, void *, u32, void *, u32, u32)(ctx, rt_tex, 0, ms_tex, 0, FMT_BGRA8);
    mode = 0;
}

int tough_upload_us = 6000;
static i64 upload_spent;                             /* this frame's copies, of tough_upload_us */
static int upload_deferred, upload_deferred_last;
int gpu_uploads_deferred(void) { return upload_deferred_last; }

#define LG_LIGHTS 4096
#define LG_CELLS 4096
#define LG_IDX (1 << 17)
static int lg_make(void) {                                   /* typed buffers the CPU rewrites each frame */
    static const u32 fmt[3] = {FMT_RGBA32F, 17 /* R32G32_UINT */, FMT_R32U}, esz[3] = {16, 8, 4}, num[3] = {LG_LIGHTS * 3, LG_CELLS, LG_IDX};
    for (int i = 0; i < 3; i++) {
        lg_buf[i] = make_buffer((usize)num[i] * esz[i], BIND_SRV, USAGE_DYNAMIC, 0);
        if (!lg_buf[i]) return 0;
        u32 desc[4] = {fmt[i], 1 /* BUFFER */, 0, num[i]};
        if (M(dev, DEV_CreateSRV, HRESULT, void *, const void *, void **)(dev, lg_buf[i], desc, &lg_srv[i]) < 0) return 0;
    }
    return 1;
}

int gpu_light_grid(const GpuLightGrid *g) {
    if (lg_ok < 0) lg_ok = dev ? lg_make() : 0;
    if (!g || !lg_ok) return lg_ok;
    const void *src[3] = {g->lights, g->cells, g->idx};
    usize bytes[3] = {(usize)(g->nlights < LG_LIGHTS ? g->nlights : LG_LIGHTS) * 48, (usize)(g->ncells < LG_CELLS ? g->ncells : LG_CELLS) * 8,
                      (usize)(g->nidx < LG_IDX ? g->nidx : LG_IDX) * 4};
    for (int i = 0; i < 3; i++) {
        Mapped m;
        if (M(ctx, CTX_Map, HRESULT, void *, u32, u32, u32, Mapped *)(ctx, lg_buf[i], 0, MAP_DISCARD, 0, &m) < 0) return 0;
        if (bytes[i]) mem_copy(m.data, src[i], bytes[i]);
        M(ctx, CTX_Unmap, void, void *, u32)(ctx, lg_buf[i], 0);
    }
    return 1;
}

static void *mesh_texture(Image *img);
void gpu_frame(int w, int h, const GpuParams *p) {
    upload_deferred_last = upload_deferred;
    upload_deferred = 0;
    upload_spent = 0;
    /* started over between frames once three quarters full, rather than when it runs out mid-frame (which drops
     * that frame's late pictures: a flicker) */
    if ((atlas_y + atlas_row) * 4 > ATLAS * 3) atlas_over = 1;
    if (atlas_over) { atlas_over = 0; atlas_x = atlas_y = atlas_row = 0; atlas_gen++; gpu_atlas_fill = 0; }   /* it ran out: started over */
    static int last_msaa = -1;
    if (last_msaa != tough_msaa) { last_msaa = tough_msaa; rt_w = -1; }      /* changed: the targets again */
    int want = tough_hdr > 0 && (p->hdr[0] > 1.01f || p->hdr[1] > 1.01f || p->lg[3] > 0);   /* by day nothing is beyond
                                                        white: the plain target, as before (switched at dusk, dawn) */
    if (hdr_want != want) { hdr_want = want; rt_w = -1; }
    ensure_target(w, h);
    scene_done = 0;                                  /* drawn into the scene's target till the 3D is done */
    cur_rtv = ms_on ? ms_rtv : hdr_on ? hdr_rtv : rt_rtv;
    prof_begin();
    gpu_draw_calls = draws_now;                      /* the frame before's */
    draws_now = 0;
    ms_pending = ms_on;
    Mapped m;
    if (M(ctx, CTX_Map, HRESULT, void *, u32, u32, u32, Mapped *)(ctx, cbuf, 0, MAP_DISCARD, 0, &m) >= 0) {
        mem_copy(m.data, p, sizeof *p);
        GpuParams *q = m.data;
        if (!hdr_on) { q->hdr[0] = q->hdr[1] = 1; q->hdr[3] = 0; }   /* clipped at white: as before */
        M(ctx, CTX_Unmap, void, void *, u32)(ctx, cbuf, 0);
    }
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &cur_rtv, cur_dsv);
    Viewport vp = {0, 0, (f32)w, (f32)h, 0, 1};
    M(ctx, CTX_RSSetViewports, void, u32, const Viewport *)(ctx, 1, &vp);
    M(ctx, CTX_VSSetCB, void, u32, u32, void *const *)(ctx, 0, 1, &cbuf);
    M(ctx, CTX_PSSetCB, void, u32, u32, void *const *)(ctx, 0, 1, &cbuf);
    void *samplers[4] = {sampler, sampler_aniso, shadow_cmp, sampler_smooth};   /* s3: smooth, for stretched images */
    M(ctx, CTX_PSSetSamplers, void, u32, u32, void *const *)(ctx, 0, 4, samplers);
    if (lg_ok > 0) M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 8, 3, lg_srv);   /* the light grid */
    if (g3d_detail_img) {                            /* the grain (g3d_detail) */
        void *dt = mesh_texture(g3d_detail_img);
        if (dt) M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 7, 1, &dt);
    }
    f32 blend_factor[4] = {0, 0, 0, 0};
    M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, blend_premul, blend_factor, 0xFFFFFFFF);
    M(ctx, CTX_IASetTopology, void, u32)(ctx, 4);   /* triangle list */
    mode = 0;
    bound_vb = bound_tex = 0;
}

static void bind_2d(void) {
    if (mode == 2) return;
    mode = 2;
    M(ctx, CTX_IASetLayout, void, void *)(ctx, layout2d);
    M(ctx, CTX_VSSetShader, void, void *, void *const *, u32)(ctx, vs2d, 0, 0);
    M(ctx, CTX_PSSetShader, void, void *, void *const *, u32)(ctx, ps2d, 0, 0);
    void *srv[2] = {atlas_srv, screen_srv};
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 0, 2, srv);
    M(ctx, CTX_OMSetDepth, void, void *, u32)(ctx, depth_off, 0);
    M(ctx, CTX_RSSetState, void, void *)(ctx, raster_2d);
}

static void bind_3d(void) {
    if (mode == 3) return;
    mode = 3;
    M(ctx, CTX_IASetLayout, void, void *)(ctx, layout3d);
    M(ctx, CTX_VSSetShader, void, void *, void *const *, u32)(ctx, vs3d, 0, 0);
    M(ctx, CTX_PSSetShader, void, void *, void *const *, u32)(ctx, water_depth ? 0 : ps3d, 0, 0);   /* the water's depth: no colour */
    void *ds = water_depth ? depth_on : water_pass && water_once && depth_water ? depth_water
             : (water_pass || glass_pass) && depth_nowrite ? depth_nowrite : depth_on;
    M(ctx, CTX_OMSetDepth, void, void *, u32)(ctx, ds, 0);
    M(ctx, CTX_RSSetState, void, void *)(ctx, tough_wireframe && raster_wire ? raster_wire : raster_3d);
}

/* upload into a dynamic buffer that grows as needed */
static void *upload(void **buf, usize *cap, u32 bind, const void *data, usize bytes) {
    if (bytes > *cap) {
        RELEASE(*buf);
        *cap = bytes * 2;
        *buf = make_buffer(*cap, bind, USAGE_DYNAMIC, 0);
    }
    Mapped m;
    if (!*buf || M(ctx, CTX_Map, HRESULT, void *, u32, u32, u32, Mapped *)(ctx, *buf, 0, MAP_DISCARD, 0, &m) < 0) return 0;
    mem_copy(m.data, data, bytes);
    M(ctx, CTX_Unmap, void, void *, u32)(ctx, *buf, 0);
    return *buf;
}

void gpu_quads(const GpuQuadVertex *v, int n) {
    if (n <= 0 || !upload(&quad_vb, &quad_cap, BIND_VB, v, sizeof *v * (usize)n)) return;
    bind_2d();
    bound_vb = 0;
    u32 stride = sizeof *v, offset = 0;
    M(ctx, CTX_IASetVB, void, u32, u32, void *const *, const u32 *, const u32 *)(ctx, 0, 1, &quad_vb, &stride, &offset);
    M(ctx, CTX_Draw, void, u32, u32)(ctx, (u32)n, 0);
    draws_now++;
}

void gpu_clear_depth(void) {
    M(ctx, CTX_ClearDSV, void, void *, u32, f32, u8)(ctx, cur_dsv, 1 /* DEPTH */, 0.0f, 0);
}

typedef struct { f32 x, y, z, nx, ny, nz; u32 color; f32 u, v; u32 axes; } MeshVertex;

/* an image as a mesh texture: its own texture with a full mipmap chain, made on first use */
static void *mesh_texture(Image *img) {
    if (img->gpu_tex) return img->gpu_tex;
    TexDesc d = {(u32)img->w, (u32)img->h, 0, 1, FMT_BGRA8, 1, 0, USAGE_DEFAULT, BIND_SRV | BIND_RT, 0, 1 /* GENERATE_MIPS */};
    void *t = 0;
    M(dev, DEV_CreateTexture2D, HRESULT, const TexDesc *, const void *, void **)(dev, &d, 0, &t);
    if (!t) return 0;
    M(ctx, CTX_UpdateSub, void, void *, u32, const Box *, const void *, u32, u32)(ctx, t, 0, 0, img->px, (u32)img->w * 4, 0);
    img->gpu_tex = make_srv(t);
    RELEASE(t);                                      /* the view keeps the texture alive */
    if (img->gpu_tex) M(ctx, CTX_GenerateMips, void, void *)(ctx, img->gpu_tex);
    return img->gpu_tex;
}

static u32 rgba8(u32 c) { return (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16 | 0xFF000000u; }

typedef struct { void *vb, *ib; u32 count; } GpuMesh;

/* A mesh on the GPU: shared vertices and an index buffer. The colour belongs to the triangle in a
 * Mesh, so a vertex is copied only where triangles of different colours meet at it. */
static GpuMesh *upload_mesh(const Mesh *m) {
    usize corners = (usize)m->ntris * 3;
    MeshVertex *v = plat_alloc(sizeof *v * corners);
    u32 *idx = plat_alloc(sizeof(u32) * corners), *first = plat_alloc(sizeof(u32) * ((usize)m->nverts + 1));
    GpuMesh *g = plat_alloc(sizeof *g);
    u32 nv = 0;
    const MeshParts *P = g3d_mesh_parts(m);              /* a big mesh: its triangles part by part */
    const u32 *order = P && P->ntris == m->ntris ? P->order : 0;
    for (int t = 0; t < m->ntris; t++) {
        const Tri *tr = &m->tris[order ? order[t] : (u32)t];
        int corner[3] = {tr->a, tr->b, tr->c};
        u32 tcol = rgba8(tr->color);
        for (int k = 0; k < 3; k++) {
            int vi = corner[k];
            u32 at = first[vi];                      /* 1 + first copy of this vertex, 0 for none yet */
            u32 col = m->verts[vi].color ? rgba8(m->verts[vi].color & 0xFFFFFF) : tcol;   /* its own colour, or the triangle's */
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
    g->vb = make_buffer(sizeof *v * nv, BIND_VB, USAGE_IMMUTABLE, v);
    g->ib = make_buffer(sizeof(u32) * corners, BIND_IB, USAGE_IMMUTABLE, idx);
    g->count = (u32)corners;
    plat_free(v, sizeof *v * corners);
    plat_free(idx, sizeof(u32) * corners);
    plat_free(first, sizeof(u32) * ((usize)m->nverts + 1));
    return g;
}

void gpu_mesh_prepare(Mesh *m) {
    if (!m->gpu && m->ntris > 0 && dev) m->gpu = upload_mesh(m);
}

void gpu_texture_free(void *tex) { RELEASE(tex); }

void gpu_mesh_free(void *gpu) {
    GpuMesh *g = gpu;
    if (!g) return;
    RELEASE(g->vb);
    RELEASE(g->ib);
    plat_free(g, sizeof *g);
}

int gpu_shadows_ready(void) { ensure_shadow_map(); return shadow_dsv && shadow_srv && shadow_vs[0] && shadow_vs[1] && shadow_raster && shadow_depth && shadow_cmp; }

/* the sun's view: depth only into one half of the shadow map */
void gpu_shadow_begin(int c) {
    void *none = 0;
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 3, 1, &none);  /* not read while it is drawn */
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, shadow_dsv);
    if (c == 0) M(ctx, CTX_ClearDSV, void, void *, u32, f32, u8)(ctx, shadow_dsv, 1, 1.0f, 0);
    Viewport vp = {(f32)(c * shadow_made), 0, (f32)shadow_made, (f32)shadow_made, 0, 1};
    M(ctx, CTX_RSSetViewports, void, u32, const Viewport *)(ctx, 1, &vp);
    M(ctx, CTX_IASetLayout, void, void *)(ctx, layout3d);
    M(ctx, CTX_VSSetShader, void, void *, void *const *, u32)(ctx, shadow_vs[c], 0, 0);
    M(ctx, CTX_PSSetShader, void, void *, void *const *, u32)(ctx, 0, 0, 0);
    M(ctx, CTX_OMSetDepth, void, void *, u32)(ctx, shadow_depth, 0);
    M(ctx, CTX_RSSetState, void, void *)(ctx, shadow_raster);
    shadow_casc = c;
    mode = 4;
}

/* The sea is drawn last, over a copy of the frame so far, reading its depth (not writing it): its
 * reflections are rays marched through that depth. 0 when there is nothing to read. */
int gpu_water_begin(void) {
    if (!scene_tex || !scene_srv || !cur_dsrv || !cur_ro) return 0;
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, 0);
    if (ms_on) {                                     /* the frame so far resolved; its depth made plain */
        M(ctx, CTX_Resolve, void, void *, u32, void *, u32, u32)(ctx, scene_tex, 0, ms_tex, 0, scene_fmt);
        M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &rdepth_rtv, 0);
        M(ctx, CTX_IASetLayout, void, void *)(ctx, 0);
        M(ctx, CTX_VSSetShader, void, void *, void *const *, u32)(ctx, vsblit, 0, 0);
        M(ctx, CTX_PSSetShader, void, void *, void *const *, u32)(ctx, psdepth, 0, 0);
        M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 6, 1, &ms_dsrv);
        M(ctx, CTX_OMSetDepth, void, void *, u32)(ctx, depth_off, 0);
        M(ctx, CTX_RSSetState, void, void *)(ctx, raster_2d);
        f32 bf[4] = {0, 0, 0, 0};
        M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, 0, bf, 0xFFFFFFFF);
        M(ctx, CTX_Draw, void, u32, u32)(ctx, 3, 0);
        M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, blend_premul, bf, 0xFFFFFFFF);
        void *none = 0;
        M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 6, 1, &none);
        M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, 0);
    } else M(ctx, CTX_CopyResource, void, void *, void *)(ctx, scene_tex, hdr_on ? hdr_tex : rt_tex);
    if (ms_on && depth_water) {                      /* the rays read the resolved copy: the water's own depth can */
        M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &cur_rtv, cur_dsv);   /* go in first, alone, */
        water_depth = 1;                             /* so each pixel is coloured once, by the nearest water */
        mode = 0;
        return 2;
    }
    gpu_water_shade();
    return 1;
}

int gpu_water_shade(void) {
    water_once = water_depth;
    water_depth = 0;
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &cur_rtv, cur_ro);
    void *srv[2] = {scene_srv, cur_dsrv};
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 4, 2, srv);
    water_pass = 1;
    mode = 0;
    return 1;
}

void gpu_water_end(void) {
    void *none[2] = {0, 0};
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 4, 2, none);
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &cur_rtv, cur_dsv);
    water_pass = water_once = water_depth = 0;
    mode = 0;
}

/* glass, after all else: blended over what is behind it, the depth tested but not written */
void gpu_glass_begin(void) { glass_pass = 1; mode = 0; }
void gpu_glass_end(void) { glass_pass = 0; mode = 0; }

/* back to the frame, the shadow map now to read */
void gpu_shadow_end(void) {
    shadow_casc = -1;
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &cur_rtv, cur_dsv);
    Viewport vp = {0, 0, (f32)rt_w, (f32)rt_h, 0, 1};
    M(ctx, CTX_RSSetViewports, void, u32, const Viewport *)(ctx, 1, &vp);
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 3, 1, &shadow_srv);
    mode = 0;
}

/* the frame's instances, every pass's, in one upload; the draws below pick their part of it */
static int inst_ok;
void gpu_instances(const GpuInstance *inst, int n) {
    inst_ok = n > 0 && upload(&inst_vb, &inst_cap, BIND_VB, inst, sizeof *inst * (usize)n);
    bound_vb = 0;
}

static void mesh_draw(Mesh *m, u32 index0, u32 count, int first, int n);
void gpu_mesh_draw(Mesh *m, int first, int n) { mesh_draw(m, 0, 0, first, n); }
void gpu_mesh_draw_part(Mesh *m, u32 index0, u32 count, int inst) { if (count) mesh_draw(m, index0, count, inst, 1); }

/* count 0: all of its triangles */
static void mesh_draw(Mesh *m, u32 index0, u32 count, int first, int n) {
    if (!inst_ok || n <= 0 || m->ntris <= 0) return;
    u32 mat = m->material & 255;
    if (shadow_casc >= 0 && (mat == MAT_WATER || mat == MAT_EMISSIVE || mat == MAT_GLASS || mat >= MAT_GLOW_ADD || m->material & MAT_NO_SHADOW)) return;   /* water, lamps, glass, the ground cast none */
    if (!m->gpu) {                                   /* first use: its copy, unless this frame's copies are spent */
        if (tough_upload_us > 0 && !tough_shot && upload_spent >= tough_upload_us) { upload_deferred++; return; }
        i64 t = plat_now_us();
        m->gpu = upload_mesh(m);
        upload_spent += plat_now_us() - t;
    }
    GpuMesh *g = m->gpu;
    if (!g->vb || !g->ib) return;
    if (shadow_casc < 0) {
        if (mode != 3) bound_vb = 0;                 /* 2D or a pass between: the buffers again */
        bind_3d();
        void *tex = m->texture ? mesh_texture(m->texture) : 0;
        if (tex != bound_tex) {
            M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 2, 1, &tex);
            bound_tex = tex;
        }
    }
    if (g->vb != bound_vb) {
        void *vbs[2] = {g->vb, inst_vb};
        u32 strides[2] = {sizeof(MeshVertex), sizeof(GpuInstance)}, offsets[2] = {0, 0};
        M(ctx, CTX_IASetVB, void, u32, u32, void *const *, const u32 *, const u32 *)(ctx, 0, 2, vbs, strides, offsets);
        M(ctx, CTX_IASetIB, void, void *, u32, u32)(ctx, g->ib, FMT_R32U, 0);
        bound_vb = g->vb;
    }
    M(ctx, CTX_DrawIndexedInstanced, void, u32, u32, u32, i32, u32)(ctx, count ? count : g->count, (u32)n, index0, 0, (u32)first);
    draws_now++;
}

void gpu_screen_image(const u32 *pixels, int w, int h) {
    if (!screen_tex || w != screen_w || h != screen_h) {
        RELEASE(screen_srv);
        RELEASE(screen_tex);
        screen_tex = make_texture(w, h, FMT_BGRA8, BIND_SRV, USAGE_DEFAULT);
        screen_srv = screen_tex ? make_srv(screen_tex) : 0;
        screen_w = w;
        screen_h = h;
        mode = 0;                                    /* rebind the new view */
    }
    if (screen_tex)
        M(ctx, CTX_UpdateSub, void, void *, u32, const Box *, const void *, u32, u32)(ctx, screen_tex, 0, 0, pixels, (u32)w * 4, 0);
}

/* images live in one big texture, packed in shelves on first use. Nothing is taken out of it one by one, and
 * a game makes images for as long as it runs (a dial for each car driven, letters at a new size): when one
 * finds no room the atlas starts over at the next frame, and every image is packed again as it is next
 * drawn - gpu_ok holds the filling it was packed in. The image that found no room is not drawn for that one
 * frame; the quads already waiting keep their places, which is why it does not start over at once. */
int gpu_image(Image *img, f32 *u0, f32 *v0, f32 *u1, f32 *v1) {
    if (img->gpu_ok != atlas_gen) {
        if (img->w > ATLAS || img->h > ATLAS) return 0;
        if (atlas_x + img->w > ATLAS) { atlas_x = 0; atlas_y += atlas_row + 1; atlas_row = 0; }
        if (atlas_y + img->h > ATLAS) { atlas_over = 1; return 0; }   /* full */
        img->gpu_x = atlas_x;
        img->gpu_y = atlas_y;
        atlas_x += img->w + 1;
        if (img->h > atlas_row) atlas_row = img->h;
        Box b = {(u32)img->gpu_x, (u32)img->gpu_y, 0, (u32)(img->gpu_x + img->w), (u32)(img->gpu_y + img->h), 1};
        M(ctx, CTX_UpdateSub, void, void *, u32, const Box *, const void *, u32, u32)(ctx, atlas_tex, 0, &b, img->px, (u32)img->w * 4, 0);
        img->gpu_ok = atlas_gen;
        gpu_atlas_fill = (atlas_y + atlas_row) * 100 / ATLAS;
    }
    *u0 = (f32)img->gpu_x / ATLAS;
    *v0 = (f32)img->gpu_y / ATLAS;
    *u1 = (f32)(img->gpu_x + img->w) / ATLAS;
    *v1 = (f32)(img->gpu_y + img->h) / ATLAS;
    return 1;
}

/* ---------------------------------------------------------------- present */

void gpu_present(const u32 *cpu_pixels, int w, int h, int client_w, int client_h) {
    if (client_w <= 0 || client_h <= 0) return;
    if (cpu_pixels) {                                /* a CPU-rendered frame: upload it first */
        ensure_target(w, h);
        ms_pending = 0;
        scene_done = 1;
        M(ctx, CTX_UpdateSub, void, void *, u32, const Box *, const void *, u32, u32)(ctx, rt_tex, 0, 0, cpu_pixels, (u32)w * 4, 0);
    }
    resolve_frame();
    if (!back_rtv || client_w != back_w || client_h != back_h) {
        RELEASE(back_rtv);
        M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 0, 0, 0);
        M(swap, SC_ResizeBuffers, HRESULT, u32, u32, u32, u32, u32)(swap, 0, (u32)client_w, (u32)client_h, 0, tearing ? 2048 : 0);
        void *buf = 0;
        M(swap, SC_GetBuffer, HRESULT, u32, const GUID *, void **)(swap, 0, &IID_Texture2D, &buf);
        if (!buf) return;
        back_rtv = make_rtv(buf);
        RELEASE(buf);
        back_w = client_w;
        back_h = client_h;
    }
    M(ctx, CTX_OMSetRT, void, u32, void *const *, void *)(ctx, 1, &back_rtv, 0);
    Viewport vp = {0, 0, (f32)client_w, (f32)client_h, 0, 1};
    M(ctx, CTX_RSSetViewports, void, u32, const Viewport *)(ctx, 1, &vp);
    M(ctx, CTX_IASetLayout, void, void *)(ctx, 0);
    M(ctx, CTX_IASetTopology, void, u32)(ctx, 4);
    M(ctx, CTX_VSSetShader, void, void *, void *const *, u32)(ctx, vsblit, 0, 0);
    M(ctx, CTX_PSSetShader, void, void *, void *const *, u32)(ctx, psblit, 0, 0);
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 0, 1, &rt_srv);
    void *smp = tough_render_scale < 100 && sampler_smooth ? sampler_smooth : sampler;   /* drawn smaller: smooth, else pixel-exact */
    M(ctx, CTX_PSSetSamplers, void, u32, u32, void *const *)(ctx, 0, 1, &smp);
    M(ctx, CTX_OMSetDepth, void, void *, u32)(ctx, depth_off, 0);
    M(ctx, CTX_RSSetState, void, void *)(ctx, raster_2d);
    f32 blend_factor[4] = {0, 0, 0, 0};
    M(ctx, CTX_OMSetBlend, void, void *, const f32 *, u32)(ctx, 0, blend_factor, 0xFFFFFFFF);
    M(ctx, CTX_Draw, void, u32, u32)(ctx, 3, 0);
    void *none = 0;
    M(ctx, CTX_PSSetSRV, void, u32, u32, void *const *)(ctx, 0, 1, &none);   /* rt_tex is a target again next frame */
    prof_end();
    M(swap, SC_Present, HRESULT, u32, u32)(swap, tough_vsync ? 1 : 0, tearing && !tough_vsync ? 0x200 /* ALLOW_TEARING */ : 0);
    mode = 0;
}

int gpu_readback(u32 *dst, int w, int h) {
    if (!rt_tex || w != rt_w || h != rt_h) return 0;
    resolve_frame();
    if (!stage_tex) stage_tex = make_texture(w, h, FMT_BGRA8, 0, USAGE_STAGING);
    if (!stage_tex) return 0;
    M(ctx, CTX_CopyResource, void, void *, void *)(ctx, stage_tex, rt_tex);
    Mapped m;
    if (M(ctx, CTX_Map, HRESULT, void *, u32, u32, u32, Mapped *)(ctx, stage_tex, 0, MAP_READ, 0, &m) < 0) return 0;
    for (int y = 0; y < h; y++) mem_copy(dst + y * w, (u8 *)m.data + (usize)y * m.pitch, (usize)w * 4);
    M(ctx, CTX_Unmap, void, void *, u32)(ctx, stage_tex, 0);
    return 1;
}
