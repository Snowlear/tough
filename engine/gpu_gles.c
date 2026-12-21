/*
 * Tough GPU back end: OpenGL ES 3.0 through EGL, the GPU interface every Android phone provides.
 *
 * No SDK headers and nothing linked: libEGL.so and libGLESv3.so (both part of Android) are loaded at run
 * time and their functions declared here by hand, as the sound's AAudio is. The shaders below are ours,
 * the Direct3D ones (gpu_d3d11.c) in GLSL. If anything is missing - no ES 3.0, a shader the driver will
 * not take - gpu_init returns 0 and the engine keeps using its CPU renderer.
 *
 * Frame: everything is drawn into an offscreen texture of the render size (gfx_w x gfx_h), which is then
 * stretched over the window's part the platform names (gpu_gles_view) and shown with eglSwapBuffers.
 * The picture is kept upside down in that texture, by OpenGL's reckoning: every vertex shader turns y
 * over, so row 0 of the texture is the top of the frame, as in Direct3D, and texture coordinates, the
 * shadow map and a readback are the same arithmetic as there.
 *
 * Made for a phone's GPU, which draws a frame tile by tile out of fast memory of its own and pays for
 * every time a target is fetched from or stored to main memory:
 *   - a frame is one pass: the sun's two cascades, then the scene and the 2D, never back and forth;
 *   - what need not be kept is thrown away by name (glInvalidateFramebuffer): the depth, the samples;
 *   - a frame that starts with a clear of the whole screen is not fetched first;
 *   - smooth edges are resolved by the GPU as it stores a tile where it can (EXT_multisampled_render_
 *     to_texture), else from multisampled renderbuffers with a blit;
 *   - opaque things are drawn without blending; vertices are 32 bytes, indices 16 bits when they fit.
 *
 * Where ES 3.0 cannot do what Direct3D 11 does:
 *   - the light grid (lights per cell, read from buffers in the pixel shader): not here, gpu_light_grid
 *     says 0 and g3d sends the nearest G3D_LIGHTS, as with Metal;
 *   - light beyond white and bloom (tough_hdr): not here, clipped at white;
 *   - the sea mirrors the sky, not the frame: a look back into the frame would cost a copy of it and of
 *     its depth and 44 steps a pixel;
 *   - depth is reversed and float, as in Direct3D, only with EXT_clip_control; without it OpenGL's own
 *     -1..1 depth in 24 bits, with the near plane at 10 cm instead of 5 to make up for some of it;
 *   - a draw cannot start at instance N: the instances' place in their buffer is moved instead (one call
 *     with ES 3.1, seven without);
 *   - no wireframe (tough_wireframe), no GPU timing (tough_gpu_profile).
 *
 * The EGL context belongs to the thread that calls gpu_init, and every other call here must come from it.
 * The platform says when the window comes and goes (gpu_gles_window); a context the system took away
 * (EGL_CONTEXT_LOST) is made again, and every mesh and image is copied again when it is next drawn.
 */
#include "tough.h"

void *dlopen(const char *name, int flags);
void *dlsym(void *lib, const char *name);
typedef long gl_word;                                /* GLsizeiptr, GLintptr: a machine word */

/* ---------------------------------------------------------------- EGL and OpenGL ES, by hand */
#define EGL_FUNCS(X) \
    X(void *, GetDisplay, (void *native)) \
    X(u32, Initialize, (void *dpy, i32 *major, i32 *minor)) \
    X(u32, ChooseConfig, (void *dpy, const i32 *attr, void **configs, i32 size, i32 *count)) \
    X(u32, GetConfigAttrib, (void *dpy, void *config, i32 attr, i32 *value)) \
    X(void *, CreateContext, (void *dpy, void *config, void *share, const i32 *attr)) \
    X(u32, DestroyContext, (void *dpy, void *ctx)) \
    X(void *, CreateWindowSurface, (void *dpy, void *config, void *window, const i32 *attr)) \
    X(void *, CreatePbufferSurface, (void *dpy, void *config, const i32 *attr)) \
    X(u32, DestroySurface, (void *dpy, void *surface)) \
    X(u32, MakeCurrent, (void *dpy, void *draw, void *read, void *ctx)) \
    X(u32, SwapBuffers, (void *dpy, void *surface)) \
    X(u32, SwapInterval, (void *dpy, i32 interval)) \
    X(u32, QuerySurface, (void *dpy, void *surface, i32 attr, i32 *value)) \
    X(const char *, QueryString, (void *dpy, i32 name)) \
    X(i32, GetError, (void)) \
    X(u32, BindAPI, (u32 api)) \
    X(void *, GetProcAddress, (const char *name))
enum { EGL_ALPHA_SIZE = 0x3021, EGL_BLUE_SIZE = 0x3022, EGL_GREEN_SIZE = 0x3023, EGL_RED_SIZE = 0x3024, EGL_DEPTH_SIZE = 0x3025,
       EGL_NATIVE_VISUAL_ID = 0x302E, EGL_SURFACE_TYPE = 0x3033, EGL_NONE = 0x3038, EGL_RENDERABLE_TYPE = 0x3040,
       EGL_EXTENSIONS = 0x3055, EGL_HEIGHT = 0x3056, EGL_WIDTH = 0x3057, EGL_CONTEXT_CLIENT_VERSION = 0x3098,
       EGL_OPENGL_ES_API = 0x30A0, EGL_PBUFFER_BIT = 1, EGL_WINDOW_BIT = 4, EGL_OPENGL_ES3_BIT = 0x40, EGL_CONTEXT_LOST = 0x300E };

#define GL_FUNCS(X) \
    X(u32, GetError, (void)) \
    X(const u8 *, GetString, (u32 name)) \
    X(void, GetIntegerv, (u32 name, i32 *v)) \
    X(void, GetFloatv, (u32 name, f32 *v)) \
    X(void, Enable, (u32 cap)) \
    X(void, Disable, (u32 cap)) \
    X(void, Viewport, (i32 x, i32 y, i32 w, i32 h)) \
    X(void, ClearColor, (f32 r, f32 g, f32 b, f32 a)) \
    X(void, ClearDepthf, (f32 d)) \
    X(void, Clear, (u32 mask)) \
    X(void, DepthFunc, (u32 func)) \
    X(void, DepthMask, (u8 on)) \
    X(void, BlendFunc, (u32 src, u32 dst)) \
    X(void, CullFace, (u32 face)) \
    X(void, PolygonOffset, (f32 factor, f32 units)) \
    X(void, PixelStorei, (u32 name, i32 v)) \
    X(void, Flush, (void)) \
    X(void, ReadPixels, (i32 x, i32 y, i32 w, i32 h, u32 format, u32 type, void *out)) \
    X(u32, CreateShader, (u32 type)) \
    X(void, ShaderSource, (u32 shader, i32 count, const char *const *text, const i32 *length)) \
    X(void, CompileShader, (u32 shader)) \
    X(void, GetShaderiv, (u32 shader, u32 name, i32 *v)) \
    X(void, GetShaderInfoLog, (u32 shader, i32 max, i32 *length, char *log)) \
    X(void, DeleteShader, (u32 shader)) \
    X(u32, CreateProgram, (void)) \
    X(void, AttachShader, (u32 program, u32 shader)) \
    X(void, LinkProgram, (u32 program)) \
    X(void, GetProgramiv, (u32 program, u32 name, i32 *v)) \
    X(void, GetProgramInfoLog, (u32 program, i32 max, i32 *length, char *log)) \
    X(void, UseProgram, (u32 program)) \
    X(void, DeleteProgram, (u32 program)) \
    X(i32, GetUniformLocation, (u32 program, const char *name)) \
    X(void, Uniform1i, (i32 at, i32 v)) \
    X(void, Uniform1f, (i32 at, f32 v)) \
    X(void, Uniform2f, (i32 at, f32 x, f32 y)) \
    X(void, Uniform4fv, (i32 at, i32 count, const f32 *data)) \
    X(u32, GetUniformBlockIndex, (u32 program, const char *name)) \
    X(void, UniformBlockBinding, (u32 program, u32 block, u32 binding)) \
    X(void, GenBuffers, (i32 n, u32 *names)) \
    X(void, BindBuffer, (u32 target, u32 name)) \
    X(void, BufferData, (u32 target, gl_word size, const void *data, u32 usage)) \
    X(void, DeleteBuffers, (i32 n, const u32 *names)) \
    X(void *, MapBufferRange, (u32 target, gl_word at, gl_word size, u32 access)) \
    X(u8, UnmapBuffer, (u32 target)) \
    X(void, BindBufferBase, (u32 target, u32 index, u32 name)) \
    X(void, GenVertexArrays, (i32 n, u32 *names)) \
    X(void, BindVertexArray, (u32 name)) \
    X(void, DeleteVertexArrays, (i32 n, const u32 *names)) \
    X(void, EnableVertexAttribArray, (u32 index)) \
    X(void, VertexAttribPointer, (u32 index, i32 size, u32 type, u8 normalized, i32 stride, const void *at)) \
    X(void, VertexAttribIPointer, (u32 index, i32 size, u32 type, i32 stride, const void *at)) \
    X(void, VertexAttribDivisor, (u32 index, u32 divisor)) \
    X(void, DrawArrays, (u32 mode, i32 first, i32 count)) \
    X(void, DrawElementsInstanced, (u32 mode, i32 count, u32 type, const void *at, i32 instances)) \
    X(void, GenTextures, (i32 n, u32 *names)) \
    X(void, BindTexture, (u32 target, u32 name)) \
    X(void, ActiveTexture, (u32 unit)) \
    X(void, TexStorage2D, (u32 target, i32 levels, u32 format, i32 w, i32 h)) \
    X(void, TexImage2D, (u32 target, i32 level, i32 internal, i32 w, i32 h, i32 border, u32 format, u32 type, const void *px)) \
    X(void, TexSubImage2D, (u32 target, i32 level, i32 x, i32 y, i32 w, i32 h, u32 format, u32 type, const void *px)) \
    X(void, TexParameteri, (u32 target, u32 name, i32 v)) \
    X(void, TexParameterf, (u32 target, u32 name, f32 v)) \
    X(void, GenerateMipmap, (u32 target)) \
    X(void, DeleteTextures, (i32 n, const u32 *names)) \
    X(void, GenSamplers, (i32 n, u32 *names)) \
    X(void, BindSampler, (u32 unit, u32 name)) \
    X(void, SamplerParameteri, (u32 sampler, u32 name, i32 v)) \
    X(void, GenFramebuffers, (i32 n, u32 *names)) \
    X(void, BindFramebuffer, (u32 target, u32 name)) \
    X(void, FramebufferTexture2D, (u32 target, u32 attachment, u32 textarget, u32 texture, i32 level)) \
    X(void, FramebufferRenderbuffer, (u32 target, u32 attachment, u32 rbtarget, u32 rb)) \
    X(u32, CheckFramebufferStatus, (u32 target)) \
    X(void, DeleteFramebuffers, (i32 n, const u32 *names)) \
    X(void, GenRenderbuffers, (i32 n, u32 *names)) \
    X(void, BindRenderbuffer, (u32 target, u32 name)) \
    X(void, RenderbufferStorage, (u32 target, u32 format, i32 w, i32 h)) \
    X(void, RenderbufferStorageMultisample, (u32 target, i32 samples, u32 format, i32 w, i32 h)) \
    X(void, DeleteRenderbuffers, (i32 n, const u32 *names)) \
    X(void, BlitFramebuffer, (i32 sx0, i32 sy0, i32 sx1, i32 sy1, i32 dx0, i32 dy0, i32 dx1, i32 dy1, u32 mask, u32 filter)) \
    X(void, InvalidateFramebuffer, (u32 target, i32 n, const u32 *attachments)) \
    X(void, DrawBuffers, (i32 n, const u32 *bufs)) \
    X(void, ReadBuffer, (u32 buf))
/* not in every ES 3.0: looked for, used when there */
#define GL_MORE(X) \
    X(void, ClipControlEXT, (u32 origin, u32 depth)) \
    X(void, FramebufferTexture2DMultisampleEXT, (u32 target, u32 attachment, u32 textarget, u32 texture, i32 level, i32 samples)) \
    X(void, RenderbufferStorageMultisampleEXT, (u32 target, i32 samples, u32 format, i32 w, i32 h)) \
    X(void, BindVertexBuffer, (u32 binding, u32 buffer, gl_word at, i32 stride)) \
    X(void, VertexAttribFormat, (u32 index, i32 size, u32 type, u8 normalized, u32 at)) \
    X(void, VertexAttribBinding, (u32 index, u32 binding)) \
    X(void, VertexBindingDivisor, (u32 binding, u32 divisor))
#define X(r, n, a) static r (*egl##n) a;
EGL_FUNCS(X)
#undef X
#define X(r, n, a) static r (*gl##n) a;
GL_FUNCS(X)
GL_MORE(X)
#undef X

enum { GL_TRIANGLES = 4, GL_DEPTH_BUFFER_BIT = 0x100, GL_COLOR_BUFFER_BIT = 0x4000, GL_LESS = 0x201, GL_LEQUAL = 0x203,
       GL_GREATER = 0x204, GL_ONE = 1, GL_ONE_MINUS_SRC_ALPHA = 0x303, GL_BACK = 0x405, GL_CULL_FACE = 0xB44,
       GL_DEPTH_TEST = 0xB71, GL_BLEND = 0xBE2, GL_DITHER = 0xBD0, GL_POLYGON_OFFSET_FILL = 0x8037, GL_TEXTURE_2D = 0xDE1,
       GL_UNSIGNED_BYTE = 0x1401, GL_UNSIGNED_SHORT = 0x1403, GL_UNSIGNED_INT = 0x1405, GL_FLOAT = 0x1406,
       GL_INT_2_10_10_10_REV = 0x8D9F, GL_RGBA = 0x1908, GL_RGBA8 = 0x8058, GL_DEPTH_COMPONENT16 = 0x81A5,
       GL_DEPTH_COMPONENT24 = 0x81A6, GL_DEPTH_COMPONENT32F = 0x8CAC, GL_NEAREST = 0x2600, GL_LINEAR = 0x2601,
       GL_LINEAR_MIPMAP_LINEAR = 0x2703, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER = 0x2801,
       GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_REPEAT = 0x2901, GL_CLAMP_TO_EDGE = 0x812F,
       GL_TEXTURE_COMPARE_MODE = 0x884C, GL_TEXTURE_COMPARE_FUNC = 0x884D, GL_COMPARE_REF_TO_TEXTURE = 0x884E,
       GL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FE, GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FF, GL_TEXTURE0 = 0x84C0,
       GL_ARRAY_BUFFER = 0x8892, GL_ELEMENT_ARRAY_BUFFER = 0x8893, GL_UNIFORM_BUFFER = 0x8A11, GL_STREAM_DRAW = 0x88E0,
       GL_STATIC_DRAW = 0x88E4, GL_DYNAMIC_DRAW = 0x88E8, GL_MAP_WRITE_BIT = 2, GL_MAP_INVALIDATE_RANGE_BIT = 4,
       GL_MAP_UNSYNCHRONIZED_BIT = 0x20, GL_FRAGMENT_SHADER = 0x8B30, GL_VERTEX_SHADER = 0x8B31, GL_COMPILE_STATUS = 0x8B81,
       GL_LINK_STATUS = 0x8B82, GL_FRAMEBUFFER = 0x8D40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_DRAW_FRAMEBUFFER = 0x8CA9,
       GL_RENDERBUFFER = 0x8D41, GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_DEPTH_ATTACHMENT = 0x8D00, GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
       GL_COLOR = 0x1800, GL_MAX_SAMPLES = 0x8D57, GL_MAX_TEXTURE_SIZE = 0xD33, GL_MAJOR_VERSION = 0x821B,
       GL_MINOR_VERSION = 0x821C, GL_RENDERER = 0x1F01, GL_EXTENSIONS = 0x1F03, GL_LOWER_LEFT_EXT = 0x8CA1,
       GL_ZERO_TO_ONE_EXT = 0x935F };

/* ---------------------------------------------------------------- shaders (ours)
 * GLSL ES 3.00, each put together from: the version line, the #defines of its kind, and the texts below.
 * Positions, depths and texture coordinates are highp everywhere; only colours on their way from the
 * vertex to the pixel are mediump. */
#define PARAMS \
    "layout(std140) uniform P { highp vec2 inv_size; highp vec2 focal; highp float near_z; highp float fog_s; highp float fog_e;\n" \
    "  highp float ambient; highp vec4 fog_color; highp float time; highp float sun; highp float shadows; highp float stexel;\n" \
    "  highp vec4 vi0; highp vec4 vi1; highp vec4 vi2; highp vec4 lightw;\n" \
    "  highp vec4 sr[2]; highp vec4 su[2]; highp vec4 sf[2]; highp vec4 sc[2]; highp vec4 sunc; highp vec4 skyz; highp vec4 skyh;\n" \
    "  highp vec4 nl; highp vec4 lp[24]; highp vec4 ld[24]; highp vec4 lc[24]; highp vec4 fbank[6]; highp vec4 fbramp;\n" \
    "  highp vec4 fogt; highp vec4 lg; highp vec4 hdr; highp vec4 amb_up; highp vec4 amb_dn; highp vec4 grd; highp vec4 haze; highp vec4 cloud_eye; highp vec4 cloud_wind;\n" \
    /* ours, worked out once a frame instead of once a pixel: the far cascade's place from the near one's \
       (a scale and a shift; shk.w: a fog bank is on), the way to the sun in view space */ \
    "  highp vec4 shk; highp vec4 sho; highp vec4 sunv; };\n"

/* Liquid glass (gfx_glass, mode 9): v_p.xy the point from the shape's centre, v_p.zw its half size, v_uv.x the
 * corner radius, v_uv.y the flags (whole part) and how far it is pressed ((the rest - 0.05) / 0.85). The frame behind is the
 * blurred quarter-size copy (backdrop) and the plain half-size one (backhalf), read at gl_FragCoord. */
#define GLASS_GLSL \
    "uniform mediump sampler2D backdrop; uniform mediump sampler2D backhalf;\n" \
    "vec3 g_back(vec2 px, bool clr) { vec2 uv = px * inv_size;\n" \
    "  vec3 b = textureLod(backdrop, uv, 0.0).rgb; return clr ? mix(b, textureLod(backhalf, uv, 0.0).rgb, 0.75) : b; }\n" \
    "vec4 glass() {\n" \
    "  vec2 p = v_p.xy, hs = v_p.zw; float r = min(v_uv.x, min(hs.x, hs.y));\n" \
    "  int f = int(floor(v_uv.y)); float press = clamp((fract(v_uv.y) - 0.05) / 0.85, 0.0, 1.0);\n" \
    "  bool clr = (f & 1) != 0, contrast = (f & 2) != 0, frosted = (f & 4) != 0, solid = (f & 8) != 0, plain = (f & 16) != 0, noback = (f & 32) != 0;\n" \
    "  vec2 q = abs(p) - (hs - r); float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n" \
    "  float cover = clamp(0.5 - d / 1.5, 0.0, 1.0); if (cover <= 0.0) discard;\n" \
    "  vec2 n = (q.x > 0.0 || q.y > 0.0) ? normalize(max(q, vec2(1e-4))) : (q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0));\n" \
    "  n *= vec2(p.x < 0.0 ? -1.0 : 1.0, p.y < 0.0 ? -1.0 : 1.0);\n" \
    "  float size = 2.0 * min(hs.x, hs.y), bw = max(0.2 * size, 1.0);\n" \
    "  float x = clamp(-d / bw, 0.0, 1.0), u = 1.0 - x, u4 = u * u * u * u;\n" \
    "  float y = pow(max(1.0 - u4, 0.0), 0.25);\n" \
    "  float slope = x < 1.0 ? u * u * u * pow(max(1.0 - u4, 1e-3), -0.75) : 0.0;\n" \
    "  float nz = inversesqrt(1.0 + slope * slope * 0.25);\n" \
    "  vec2 frag = gl_FragCoord.xy; vec3 c;\n" \
    "  if (frosted) {\n" \
    "    c = noback ? vec3(0.11, 0.14, 0.21) : mix(g_back(frag, false), vec3(0.11, 0.14, 0.21), 0.5) + 0.03;\n" \
    "    if (solid) c = mix(c, vec3(0.11, 0.14, 0.21), 0.6);\n" \
    "    float hl = 1.0 - smoothstep(0.0, 1.5, -d);\n" \
    "    c += vec3(0.10 + 0.12 * max(-n.y, 0.0)) * hl;\n" \
    "  } else {\n" \
    "    float refr = (solid ? 0.3 : 1.0) * (1.0 + 0.3 * press) * (contrast ? 0.0 : 1.0);\n" \
    "    float off = 0.12 * size * (1.0 - y) * refr;\n" \
    "    vec2 sp = frag - n * off;\n" \
    "    if (noback) c = vec3(0.12, 0.15, 0.22);\n" \
    "    else {\n" \
    "      c = g_back(sp, clr);\n" \
    "      if (!plain && !contrast) { float k = 1.5 * (1.0 - y);\n" \
    "        c.r = g_back(sp - n * k, clr).r; c.b = g_back(sp + n * k, clr).b; }\n" \
    "    }\n" \
    "    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));\n" \
    "    c = mix(vec3(lum), c, 1.35);\n" \
    "    c = mix(c, vec3(1.0), 0.06 + 0.04 * (1.0 - lum));\n" \
    "    c = mix(c, c * 0.5, smoothstep(0.55, 0.95, lum) * 0.6);\n" \
    "    c = mix(c, v_col.rgb * (0.95 + 0.2 * lum), 0.86 * v_col.a);\n" \
    "    if (solid || contrast) c = mix(c, v_col.a > 0.0 ? v_col.rgb : vec3(0.13, 0.15, 0.21), contrast ? 0.9 : 0.75);\n" \
    "    vec2 L = glight; float dl = dot(n, L);\n" \
    "    float f1 = 1.0 - nz, fres = f1 * f1 * f1 * f1 * 0.5 * (1.0 + 0.5 * press);\n" \
    "    float band = 1.0 - smoothstep(0.0, max(bw * 0.3, 2.0), -d);\n" \
    "    c += (fres + band * 0.35) * (max(dl, 0.0) + max(-dl, 0.0) * 0.4 + 0.12) * (1.0 + 0.5 * press);\n" \
    "    c = mix(c, vec3(1.0), 0.3 * max(-n.y, 0.0) * (1.0 - smoothstep(0.0, 1.5, -d)));\n" \
    "    c *= 1.0 - 0.12 * (1.0 - 0.6 * v_col.a) * clamp(dot(p / hs, -L) * 0.5 + 0.5, 0.0, 1.0);\n" \
    "    c += vec3(0.25 * press) * (1.0 - 0.7 * length(p / hs));\n" \
    "    if (contrast) c = mix(c, vec3(1.0), 0.8 * (1.0 - smoothstep(1.0, 2.5, -d)));\n" \
    "  }\n" \
    "  c += (fract(52.982 * fract(dot(frag, vec2(0.06711056, 0.00583715)))) - 0.5) * (2.0 / 255.0);\n" \
    "  return vec4(clamp(c, 0.0, 1.0) * cover, cover);\n" \
    "}\n"

/* 2D quads: solid, sprite, circle, shadow, lit ball, full-screen image. Pictures come up as their bytes
 * lie in memory (blue first), so what is read from one is turned round here, not on the CPU. */
static const char vs2d_src[] =
    "precision highp float; precision highp int;\n" PARAMS
    "layout(location=0) in vec2 a_pos; layout(location=1) in vec2 a_uv; layout(location=2) in vec4 a_p;\n"
    "layout(location=3) in vec4 a_col; layout(location=4) in uint a_mode;\n"
    "out vec2 v_uv; out vec4 v_p; out mediump vec4 v_col; flat out uint v_mode;\n"
    "void main() { gl_Position = vec4(a_pos.x * 2.0 * inv_size.x - 1.0, a_pos.y * 2.0 * inv_size.y - 1.0, 0.0, 1.0);\n"
    "  v_uv = a_uv; v_p = a_p; v_col = a_col; v_mode = a_mode; }\n";
static const char fs2d_src[] =
    "precision highp float; precision highp int;\n"
    "uniform mediump sampler2D atlas; uniform mediump sampler2D atlas_lin; uniform mediump sampler2D screen;\n"
    "in vec2 v_uv; in vec4 v_p; in mediump vec4 v_col; flat in uint v_mode; out mediump vec4 o;\n"
    PARAMS
    "precision mediump sampler2D;\n#define NOISE_TEX(t,uv) textureLod(t,uv,0.0).bg\n"
#include "cloud_shader.h"
    "uniform vec2 glight;\n" GLASS_GLSL
    "void main() {\n"
    "  if (v_mode == 9u) { o = glass(); return; }\n"
    "  if (v_mode == 1u) { vec4 t = textureLod(atlas, v_uv, 0.0).bgra; o = vec4(t.rgb * t.a, t.a); return; }\n"
    "  if (v_mode == 5u) { o = vec4(textureLod(screen, v_uv, 0.0).bgr, 1.0); return; }\n"
    "  if (v_mode == 6u) { float a = textureLod(atlas, v_uv, 0.0).a * v_col.a; o = vec4(v_col.rgb * a, a); return; }\n"
    "  if (v_mode == 7u) { float a = textureLod(atlas_lin, v_uv, 0.0).a * v_col.a; o = vec4(v_col.rgb * a, a); return; }\n"
    "  if (v_mode == 8u) { vec2 xy = (v_p.xy * inv_size * 2.0 - 1.0) * vec2(1.0,-1.0) / focal;\n"
    "    vec3 d = normalize(vec3(xy,1.0)); vec3 ray = vec3(dot(vi0.xyz,d), dot(vi1.xyz,d), dot(vi2.xyz,d));\n"
    "    float j = fract(52.982 * fract(dot(v_p.xy, vec2(0.06711056,0.00583715))));\n"
    "    o = cloudDeck(atlas_lin,vec4(v_uv,v_p.zw),ray,v_col,cloud_eye,cloud_wind,time,lightw.xyz,sunc.rgb,skyh.rgb,j); return; }\n"
    "  if (v_mode >= 2u) {\n"
    "    vec2 q = v_p.xy / v_p.zw;\n"
    "    if (dot(q, q) > 1.0) discard;\n"
    "    if (v_mode == 3u) { o = vec4(0.0, 0.0, 0.0, v_col.a); return; }\n"
    "    if (v_mode == 4u) {\n"
    "      float r = v_p.z, dx = v_p.x, dy = v_p.y, r2 = r * r;\n"
    "      float ex = dx + r * 0.4, ey = dy + r * 0.4, d = ex * ex + ey * ey;\n"
    "      float k = 270.0 - d * 230.0 / (r2 * 3.0);\n"
    "      k = max(k * (1024.0 - (dx * dx + dy * dy) * 380.0 / r2) / 1024.0, 28.0);\n"
    "      vec3 c = floor(v_col.rgb * 255.0 + 0.5) * k / 256.0;\n"
    "      float spec = r2 / 14.0 + 1.0;\n"
    "      if (d < spec) c += (spec - d) * 230.0 / spec;\n"
    "      o = vec4(clamp(c / 255.0, 0.0, 1.0), 1.0); return;\n"
    "    }\n"
    "  }\n"
    "  o = vec4(v_col.rgb, 1.0);\n"
    "}\n";

/* 3D meshes: per-instance model->view rows, Gouraud light, fog per pixel, optional texture (mipmapped,
 * anisotropic where the GPU has it) whose coordinates follow the instance scale; an atlas texture repeats
 * inside the tile the vertex names. One text, several programs: SHADOW_PASS (the sun's view, depth only),
 * WATER (the sea), and for the rest SHADOWS and LIGHTS only when the frame has them, so a game that turns
 * shadows off pays nothing for them. REVZ: the depth as Direct3D has it (see the top of the file). */
static const char vs3d_src[] =
    "precision highp float; precision highp int;\n" PARAMS
    "layout(location=0) in vec3 a_pos; layout(location=1) in vec4 a_nrm; layout(location=2) in vec4 a_col;\n"
    "layout(location=3) in vec2 a_uv; layout(location=4) in uint a_ax;\n"
    "layout(location=5) in vec4 i_r0; layout(location=6) in vec4 i_r1; layout(location=7) in vec4 i_r2;\n"
    "layout(location=8) in vec4 i_lt; layout(location=9) in vec4 i_tint; layout(location=10) in vec4 i_sc;\n"
    "layout(location=11) in vec4 i_wd;\n"
    /* a point's place in the near cascade, from its view-space position turned back to the world */
    "vec3 to_light(vec3 vp) { vec3 w = vec3(dot(vi0.xyz, vp), dot(vi1.xyz, vp), dot(vi2.xyz, vp)) - sc[0].xyz;\n"
    "  return vec3(dot(sr[0].xyz, w), dot(su[0].xyz, w), dot(sf[0].xyz, w)); }\n"
    "#ifdef SHADOW_PASS\n"
    "uniform float casc;\n"
    "void main() { vec4 p = vec4(a_pos, 1.0); vec3 l = to_light(vec3(dot(i_r0, p), dot(i_r1, p), dot(i_r2, p)));\n"
    "  l = mix(l, l * shk.xyz + sho.xyz, casc);\n"
    "  l.z = max(l.z, -1.0);\n"                      /* ES 3.0 cannot leave the depth unclipped: what stands nearer the
                                                        sun than the map reaches is pressed onto its near plane */
    "#ifdef REVZ\n"
    "  gl_Position = vec4(l.x, -l.y, l.z * 0.5 + 0.5, 1.0); }\n"
    "#else\n"
    "  gl_Position = vec4(l.x, -l.y, l.z, 1.0); }\n"
    "#endif\n"
    "#else\n"
    "out vec3 v_vpos;\n"
    "#ifdef SHADOWS\n"
    "out vec3 v_ls;\n"
    "#endif\n"
    "#ifdef WATER\n"
    /* six trains of waves heading for the shore (deep water: speed from the wavelength) */
    "const vec4 WD[6] = vec4[6](vec4(-0.16, -0.99, 27.0, 0.15), vec4(0.38, -0.92, 16.0, 0.085),\n"
    "  vec4(-0.58, -0.81, 9.5, 0.05), vec4(0.12, -0.99, 5.8, 0.026), vec4(0.83, -0.56, 3.6, 0.013),\n"
    "  vec4(-0.9, -0.44, 2.3, 0.007));\n"
    "vec3 waves(vec2 p, float t) { float h = 0.0, gx = 0.0, gz = 0.0;\n"
    "  for (int i = 0; i < 6; i++) { float k = 6.2831853 / WD[i].z, w = sqrt(9.81 * k);\n"
    "    float a = k * dot(WD[i].xy, p) - w * t + float(i) * 1.7, s = sin(a), c = cos(a);\n"
    "    h += WD[i].w * s; gx += WD[i].w * k * WD[i].x * c; gz += WD[i].w * k * WD[i].y * c; }\n"
    "  return vec3(h, gx, gz); }\n"
    "out vec3 v_wpos; out vec3 v_wn; out vec2 v_wave;\n"
    "#else\n"
    "out mediump vec3 v_base; out mediump vec3 v_diffc; out mediump vec3 v_alb; out vec2 v_uv; flat out vec4 v_rect;\n"
    "out vec2 v_wxz; out float v_wy; out vec3 v_vn; flat out vec2 v_flag; flat out uint v_lmask;\n"
    "#endif\n"
    "void main() { vec3 pos = a_pos, wpos = a_pos + i_wd.xyz;\n"
    "#ifdef WATER\n"
    "  vec3 w = waves(wpos.xz, time) * a_uv.x;\n"
    "  pos.y += w.x; wpos.y += w.x; v_wn = normalize(vec3(-w.y, 1.0, -w.z)); v_wave = vec2(w.x / 0.3, a_uv.y); v_wpos = wpos;\n"
    "#endif\n"
    "  vec4 p = vec4(pos, 1.0);\n"
    "  vec3 vp = vec3(dot(i_r0, p), dot(i_r1, p), dot(i_r2, p));\n"
    "#ifdef REVZ\n"
    "  gl_Position = vec4(vp.x * focal.x, -vp.y * focal.y, near_z, vp.z);\n"
    "#else\n"
    "  gl_Position = vec4(vp.x * focal.x, -vp.y * focal.y, vp.z - 4.0 * near_z, vp.z);\n"   /* near plane: 2 * near_z */
    "#endif\n"
    "  v_vpos = vp;\n"
    "#ifdef SHADOWS\n"
    "  v_ls = to_light(vp);\n"
    "#endif\n"
    "#ifndef WATER\n"
    "  vec3 nrm = a_nrm.xyz, col = a_col.rgb * i_tint.rgb; float mat = i_wd.w;\n"
    "  float dl = max(dot(nrm, i_lt.xyz), 0.0) * (256.0 - ambient) * sun;\n"
    "  bool unlit = mat > 0.5 && mat < 2.5;\n"
    "  vec3 vn = vec3(dot(i_r0.xyz, nrm), dot(i_r1.xyz, nrm), dot(i_r2.xyz, nrm));\n"
    "  v_vn = vn * inversesqrt(max(dot(vn, vn), 1e-8)); v_alb = unlit ? vec3(0.0) : col;\n"
    /* the ambient by the way it faces: the sky's from above, the ground's from below */
    "  vec3 hemi = mix(amb_dn.rgb, amb_up.rgb, clamp(dot(vi1.xyz, v_vn) * 0.5 + 0.5, 0.0, 1.0));\n"
    "  v_base = unlit ? col : col * hemi * ambient / 256.0; v_diffc = unlit ? vec3(0.0) : col * dl * sunc.rgb / 256.0;\n"
    "  v_lmask = uint(i_tint.w); v_wxz = wpos.xz; v_wy = wpos.y;\n"
    "  vec4 s = vec4(i_sc.xyz, 1.0);\n"
    "  v_uv = vec2(a_uv.x * s[int(a_ax & 3u)], a_uv.y * s[int((a_ax >> 2u) & 3u)]);\n"
    "  v_flag = vec2((i_lt.w > 0.5 && (a_ax & 16u) == 0u) ? 1.0 : 0.0, mat);\n"
    "  uint tx = uint(max(i_lt.w, 1.0)), ty = uint(max(i_sc.w, 1.0)), t = (a_ax >> 8u) & 255u;\n"
    "  v_rect = vec4(float(t % tx) / float(tx), float(t / tx % ty) / float(ty), 1.0 / float(tx), 1.0 / float(ty));\n"
    "#endif\n"
    "}\n"
    "#endif\n";

static const char fs3d_src[] =
    "precision highp float; precision highp int;\n" PARAMS
    "#ifdef SHADOW_PASS\n"
    "void main() {}\n"
    "#else\n"
    "in vec3 v_vpos; out mediump vec4 o;\n"
    /* Shadows: the sun's view in two cascades (near and sharp, far and coarse) side by side in one depth
       map. Four taps, each the GPU's own blend of four comparisons, where Direct3D takes nine: a phone's
       pixels are small. */
    "#ifdef SHADOWS\n"
    "in vec3 v_ls;\n"
    "uniform highp sampler2DShadow shadowmap;\n"
    "float shadow_at(vec3 l, float c) { vec2 uv = vec2(l.x * 0.5 + 0.5, 0.5 - l.y * 0.5); float d = l.z * 0.5 + 0.5;\n"
    "  if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || d > 1.0) return 1.0;\n"
    "  vec2 t = vec2((uv.x + c) * 0.5, uv.y), k = vec2(stexel * 0.25, stexel * 0.5); d -= 0.0005;\n"
    "  return (textureLod(shadowmap, vec3(t + vec2(-k.x, -k.y), d), 0.0) + textureLod(shadowmap, vec3(t + vec2(k.x, -k.y), d), 0.0)\n"
    "        + textureLod(shadowmap, vec3(t + vec2(-k.x, k.y), d), 0.0) + textureLod(shadowmap, vec3(t + k, d), 0.0)) * 0.25; }\n"
    "float sun_share() { return abs(v_ls.x) < 0.96 && abs(v_ls.y) < 0.96 ? shadow_at(v_ls, 0.0) : shadow_at(v_ls * shk.xyz + sho.xyz, 1.0); }\n"
    "#endif\n"
    /* the fog: by distance, and by how deep in a fog bank (thin near the eye); the sky behind it may be a gradient */
    "vec4 fogged(vec3 c, float alpha, vec2 w) { float bank = 0.0;\n"
    "  if (shk.w > 0.5) { for (int b = 0; b < 6; b++) { vec4 r = fbank[b];\n"
    "      bank = max(bank, min(min(w.x - r.x, r.z - w.x), min(w.y - r.y, r.w - w.y))); }\n"
    "    bank = clamp(bank / fbramp.x, 0.0, 1.0) * clamp((v_vpos.z - 60.0) / 160.0, 0.0, 1.0); }\n"
    "  vec3 fc = fogt.w > 0.0 ? mix(fogt.rgb, fog_color.rgb, clamp(gl_FragCoord.y * inv_size.y / fogt.w, 0.0, 1.0)) : fog_color.rgb;\n"
    "  float air = haze.x > 0.0 ? min(1.0 - exp(-max(v_vpos.z, 0.0) * haze.x), haze.y) : 0.0;\n"
    "  return vec4(mix(c, fc * alpha, max(max(clamp((v_vpos.z - fog_s) / (fog_e - fog_s), 0.0, 1.0), air), bank)), alpha); }\n"
    /* the grade, as a film's: greyer by grd.y, an S through the mid-tones by grd.x, the light warmed and the
       shade cooled by grd.z (cooler all through below 0); before the fog, so the far meets the sky as it is */
    "vec3 graded(vec3 c) { if (grd.w < 0.5) return c;\n"
    "  if (grd.z < 0.0) { float peak = max(c.r, max(c.g,c.b)); float excess = max(0.0, peak-0.72);\n"
    "    c *= 1.0 - clamp(-grd.z*1.67,0.0,1.0) * excess*excess / ((0.28+excess)*max(peak,0.001)); }\n"
    "  float l = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "  vec3 g = clamp(mix(vec3(l), c, grd.y), 0.0, 1.0);\n"
    "  g = mix(g, g * g * (3.0 - 2.0 * g), grd.x);\n"
    "  float hi = smoothstep(0.12, 0.8, l), w = grd.z;\n"
    "  return g * mix(vec3(1.0 - 0.02 * w, 1.0 - 0.004 * w, 1.0 + 0.03 * w), vec3(1.0 + 0.05 * w, 1.0 + 0.012 * w, 1.0 - 0.06 * w), w > 0.0 ? hi : 1.0); }\n"
    "#ifdef WATER\n"
    "uniform vec4 rayBodies[36];\n"
    "uniform int rayCount;\n"
    "// World-space reflection ray against yaw-oriented ellipsoids. The affine\n"
    "// transform keeps the distance parameter in metres, even for nonuniform radii.\n"
    "vec3 reflectedBodies(vec3 origin, vec3 ray, vec3 water, float fresnel, float daylight) {\n"
    "  float closest=45.; vec3 colour=water;\n"
    "  for(int i=0;i<12;i++) {\n"
    "    if(i>=rayCount)break;\n"
    "    vec4 c=rayBodies[i*3], s=rayBodies[i*3+1], paint=rayBodies[i*3+2];\n"
    "    vec3 rel=origin-c.xyz;\n"
    "    if(dot(rel,rel)>2500.)continue;\n"
    "    mat3 turn=mat3(s.w,0.,c.w, 0.,1.,0., -c.w,0.,s.w);\n"
    "    vec3 ro=(turn*rel)*s.xyz, rd=(turn*ray)*s.xyz;\n"
    "    float a=dot(rd,rd), b=dot(rd,ro), k=dot(ro,ro)-1.;\n"
    "    float disc=b*b-a*k;\n"
    "    if(disc<0.)continue;\n"
    "    float t=(-b-sqrt(disc))/a;\n"
    "    if(t<.01 || t>=closest)continue;\n"
    "    closest=t;\n"
    "    vec3 n=normalize((ro+t*rd)*s.xyz);\n"
    "    float lit=max(dot(n,turn*normalize(lightw.xyz)),0.);\n"
    "    vec3 hit=paint.rgb*(.56*daylight+.44*lit*sunc.rgb*sun);\n"
    "    colour=mix(water,hit,clamp(fresnel+.22,0.,1.)*paint.a);\n"
    "  }\n"
    "  return colour;\n"
    "}\n"
    /* The sea, lit as water is: what comes up out of it - the Black Sea's dark green-blue, the sand under the
       shallows dimmed by the water - lit by the sun and the sky; the sky mirrored as Fresnel's law gives; the
       sun's glitter (a Beckmann spread of slopes, wider far off); foam on top. As in Direct3D, but for the
       frame's own reflection in it. The foam's noise is worked out only where there can be foam. */
    "in vec3 v_wpos; in vec3 v_wn; in vec2 v_wave;\n"
    "float hash2(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise2(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash2(i), hash2(i + vec2(1.0, 0.0)), f.x), mix(hash2(i + vec2(0.0, 1.0)), hash2(i + 1.0), f.x), f.y); }\n"
    "vec3 sky_at(vec3 r) { return r.y < 0.0 ? skyh.rgb * 0.8 : mix(skyh.rgb, skyz.rgb, pow(clamp(r.y, 0.0, 1.0), 0.45)); }\n"
    "void main() { float sh = 1.0;\n"
    "#ifdef SHADOWS\n"
    "  sh = sun_share();\n"
    "#endif\n"
    "  float t = time; vec2 p = v_wpos.xz, g = vec2(0.0);\n"
    "  float nr = clamp(1.0 - v_vpos.z / 220.0, 0.0, 1.0);\n"        /* ripples fade: no shimmer far off */
    "  if (nr > 0.0) { for (int i = 0; i < 4; i++) { float a = float(i) * 2.39996 + 0.6, k = 6.2831853 / (1.1 + float(i) * 0.63);\n"
    "      vec2 d = vec2(cos(a), sin(a)); g += d * cos(k * dot(d, p) - sqrt(9.81 * k) * t + float(i) * 3.1) * k * 0.0036; }\n"
    "    g *= nr * nr; }\n"
    "  vec3 nw = normalize(v_wn + vec3(-g.x, 0.0, -g.y));\n"
    "  vec3 Vv = normalize(-v_vpos), Vw = normalize(vec3(dot(vi0.xyz, Vv), dot(vi1.xyz, Vv), dot(vi2.xyz, Vv)));\n"
    "  vec3 Lw = normalize(lightw.xyz), Rw = reflect(-Vw, nw);\n"
    "  float day = clamp(ambient / 190.0 + sun * 0.25, 0.0, 1.0), amb = ambient / 256.0;\n"
    "  vec3 E = sunc.rgb * sun * clamp(Lw.y, 0.0, 1.0) * (1.0 - amb) * 1.4 * sh + mix(vec3(1.0), skyz.rgb * 1.6, 0.35) * amb;\n"
    "  float depth = max(v_wave.y, 0.0);\n"
    "  vec3 T = exp(-vec3(0.42, 0.1, 0.12) * depth * 2.2);\n"
    "  vec3 body = (vec3(0.02, 0.066, 0.08) * (1.0 - T) + vec3(0.8, 0.74, 0.58) * T) * E;\n"
    "  float nv = clamp(dot(nw, Vw), 0.0, 1.0), F = 0.02 + 0.98 * pow(1.0 - nv, 5.0);\n"
    "  vec3 c = body * (1.0 - F) + sky_at(Rw) * day * F;\n"
    "  vec3 H = normalize(Lw + Vw); float nh = max(dot(nw, H), 1e-3), c2 = nh * nh;\n"
    "  float m2 = clamp(0.012 + v_vpos.z * 0.00008, 0.012, 0.075);\n"
    "  float D = exp(-(1.0 - c2) / (c2 * m2)) / (3.14159 * m2 * c2 * c2);\n"
    "  float Fh = 0.02 + 0.98 * pow(1.0 - clamp(dot(H, Vw), 0.0, 1.0), 5.0);\n"
    "  c += sunc.rgb * sun * step(0.0, Lw.y) * D * Fh / (4.0 * max(nv, 0.08)) * 1.6 * sh;\n"
    "  c = mix(c, 0.8 + 0.2 * (1.0 - exp(-(c - 0.8) * 5.0)), step(0.8, c));\n"   /* glitter rolls off to white */
    "  if(rayCount>0 && v_vpos.z<100.) c=reflectedBodies(v_wpos,Rw,c,F,day);\n"
    "  float foam = 0.0;\n"
    "  if (depth < 2.4 || (v_wave.x > 0.8 && depth > 3.0 && nr > 0.0)) {\n"
    "    float nz = vnoise2(p * 0.35 + vec2(t * 0.05, 0.0)) * 0.6 + vnoise2(p * 1.3) * 0.4;\n"
    "    float band = fract(depth * 0.9 + t * 0.16 + nz * 0.25);\n"
    "    float lines = clamp(1.0 - abs(band - 0.88) / 0.07, 0.0, 1.0) * clamp(1.0 - depth / 2.4, 0.0, 1.0) * smoothstep(0.3, 0.6, nz);\n"
    "    float swash = depth < 0.4 ? clamp(1.0 - depth / 0.4, 0.0, 1.0) * smoothstep(0.25, 0.55, vnoise2(p * 2.0 + t * 0.3)) : 0.0;\n"
    "    float caps = smoothstep(0.8, 1.0, v_wave.x) * smoothstep(0.6, 0.85, vnoise2(p * 0.6 + t * 0.12)) * clamp(depth / 3.0 - 1.0, 0.0, 1.0) * nr * nr;\n"
    "    foam = clamp(lines + swash + caps * 0.8, 0.0, 1.0); }\n"
    "  float diff = amb + clamp(dot(nw, Lw), 0.0, 1.0) * (1.0 - amb) * sun * (0.35 + 0.65 * sh);\n"
    "  c = mix(c, vec3(0.9, 0.93, 0.95) * (0.3 + 0.7 * diff) * day, foam * 0.9);\n"
    "  o = fogged(graded(c), 1.0, p); }\n"
    "#else\n"
    "in mediump vec3 v_base; in mediump vec3 v_diffc; in mediump vec3 v_alb; in vec2 v_uv; flat in vec4 v_rect;\n"
    "in vec2 v_wxz; in float v_wy; in vec3 v_vn; flat in vec2 v_flag; flat in uint v_lmask;\n"
    "uniform mediump sampler2D meshtex; uniform mediump sampler2D detailtex;\n"
    /* the frame's own lights (headlamps, lamps): spots and points, fading out to their reach; only those the
       instance's mask names */
    "#ifdef LIGHTS\n"
    "vec3 own_lights(vec3 P, vec3 n, uint m) { vec3 s = vec3(0.0); int cnt = int(nl.x);\n"
    "  if (dot(P, P) > nl.y * nl.y) return s;\n"
    "  for (int i = 0; i < cnt; i++) { if (m == 0u) break; uint bit = m & 1u; m = m >> 1u; if (bit == 0u) continue;\n"
    "    vec3 d = lp[i].xyz - P; float dd = dot(d, d), r = lp[i].w;\n"
    "    if (dd > r * r) continue;\n"
    "    float dist = sqrt(dd); vec3 L = d / max(dist, 0.001); float att = 1.0 - dist / r; att *= att;\n"
    "    float spot = ld[i].w < -1.5 ? 1.0 : smoothstep(ld[i].w, lc[i].w, dot(-L, ld[i].xyz));\n"
    "    s += lc[i].rgb * att * spot * clamp(dot(n, L) * 0.5 + 0.5, 0.0, 1.0); }\n"
    "  return s; }\n"
    "#endif\n"
    /* What a shining surface mirrors, by the way the mirrored ray goes (world): the sky from the horizon up,
       the road and its dusk below, between them a town's roofline (dark blocks, lit windows at night); in a
       studio (skyz.w) a dark room with long strips of light overhead. */
    "float hash1(float x) { return fract(sin(x * 91.7) * 43758.5); }\n"
    "vec3 env_at(vec3 r, float rough) { float day = clamp(ambient / 190.0 + sun * 0.25, 0.0, 1.0);\n"
    "  if (skyz.w > 0.5) { float a = atan(r.x, r.z);\n"
    "    float strips = smoothstep(0.50 - rough, 0.56 + rough, r.y) * (1.0 - smoothstep(0.90 - rough, 0.96 + rough, r.y)) * smoothstep(0.25, 0.4 + rough, abs(sin(a * 1.5 + 0.6)));\n"
    "    float box = smoothstep(0.10 - rough, 0.14 + rough, r.y) * (1.0 - smoothstep(0.30 - rough, 0.36 + rough, r.y)) * smoothstep(0.55, 0.7 + rough, sin(a * 2.0 + 1.1));\n"
    "    vec3 room = mix(vec3(0.015, 0.017, 0.02), vec3(0.07, 0.08, 0.095), smoothstep(-0.3, 0.6, r.y));\n"
    "    vec3 flr = vec3(0.05, 0.055, 0.062) * smoothstep(-0.9, 0.0, r.y);\n"
    "    return (r.y < 0.0 ? flr : room) + vec3(1.0, 0.98, 0.95) * (strips * 1.65 + box * 1.1); }\n"
    "  vec3 sk = mix(skyh.rgb, skyz.rgb, pow(clamp(r.y, 0.0, 1.0), 0.45));\n"
    "  vec3 gnd = (vec3(0.10, 0.10, 0.105) + fog_color.rgb * 0.10) * (0.25 + 0.75 * day);\n"
    "  float a = atan(r.x, r.z) * 9.0, cell = floor(a), top = 0.03 + 0.12 * hash1(cell) * step(0.25, hash1(cell + 7.0));\n"
    "  float town = (1.0 - smoothstep(top - 0.01 - rough, top + 0.01 + rough, r.y)) * step(0.0, r.y);\n"
    "  vec3 wall = (vec3(0.16, 0.15, 0.14) + fog_color.rgb * 0.25) * (0.2 + 0.8 * day);\n"
    "  float win = step(0.72, hash1(cell * 3.1 + floor(r.y * 90.0))) * step(0.3, fract(a)) * step(fract(a), 0.8) * (1.0 - day) * (1.0 - rough * 4.0);\n"
    "  wall += vec3(1.0, 0.78, 0.45) * max(win, 0.0) * 0.9;\n"
    "  vec3 c = mix(sk, wall, town * 0.85);\n"
    "  c += sunc.rgb * sun * pow(clamp(dot(r, lightw.xyz * inversesqrt(max(dot(lightw.xyz, lightw.xyz), 1e-6))), 0.0, 1.0), 24.0) * 0.25;\n"
    "  return mix(gnd, c, smoothstep(-0.02 - rough, 0.02 + rough, r.y)); }\n"
    /* the frame's lights glancing off it: a lamp's glint on the paint as the car passes under */
    "#ifdef LIGHTS\n"
    "vec3 own_glints(vec3 P, vec3 n, vec3 Vd, uint m, float pw) { vec3 s = vec3(0.0); int cnt = int(nl.x);\n"
    "  if (dot(P, P) > nl.y * nl.y) return s;\n"
    "  for (int i = 0; i < cnt; i++) { if (m == 0u) break; uint bit = m & 1u; m = m >> 1u; if (bit == 0u) continue;\n"
    "    vec3 d = lp[i].xyz - P; float dd = dot(d, d), r = lp[i].w;\n"
    "    if (dd > r * r) continue;\n"
    "    float dist = sqrt(dd); vec3 L = d / max(dist, 0.001); float att = 1.0 - dist / r;\n"
    "    float spot = ld[i].w < -1.5 ? 1.0 : smoothstep(ld[i].w, lc[i].w, dot(-L, ld[i].xyz));\n"
    "    s += lc[i].rgb * att * att * spot * pow(clamp(dot(n, normalize(L + Vd)), 0.0, 1.0), pw); }\n"
    "  return s; }\n"
    "#endif\n"
    "float hash_s(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise_s(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(hash_s(i), hash_s(i + vec2(1.0, 0.0)), f.x), mix(hash_s(i + vec2(0.0, 1.0)), hash_s(i + 1.0), f.x), f.y); }\n"
    "void main() { float mat = v_flag.y, sh = 1.0, sheen = 0.0;\n"
    "#ifdef SHADOWS\n"
    "  if (mat < 1.5 || mat > 2.5) sh = sun_share();\n"
    "#endif\n"
    "  vec3 c = v_base + v_diffc * sh, alb = v_alb;\n"
    "#ifdef LIGHTS\n"
    "  if (mat < 0.5 || mat > 2.5) c += alb * own_lights(v_vpos, normalize(v_vn), v_lmask);\n"
    "#endif\n"
    "  vec2 gx = dFdx(v_uv), gy = dFdy(v_uv);\n"
    "  if (v_flag.x > 0.5) {\n"
    "    vec2 uv = v_uv;\n"
    "    if (v_rect.z < 1.0 || v_rect.w < 1.0) {\n"
    "      gx *= v_rect.zw; gy *= v_rect.zw;\n"
    "      float m = max(length(gx), length(gy)), lim = min(v_rect.z, v_rect.w) / 8.0;\n"
    "      if (m > lim) { gx *= lim / m; gy *= lim / m; }\n"
    /* a tile repeats inside the atlas: the filter must not reach over its edge into the next tile */
    "      vec2 h = max(0.5 / vec2(textureSize(meshtex, 0)), 0.5 * max(abs(gx), abs(gy)));\n"
    "      h = min(h, v_rect.zw * 0.25);\n"
    "      uv = v_rect.xy + clamp(fract(v_uv) * v_rect.zw, h, v_rect.zw - h);\n"
    "    }\n"
    "    vec4 tx = textureGrad(meshtex, uv, gx, gy);\n"
    "    c *= tx.bgr; if (mat < 0.5 && haze.z > 0.5) sheen = 1.0 - tx.a;\n"
    /* the grain near the eye, where the world puts it: the ground's (red) on what faces up, a wall's (green)
       along a wall; a coarser copy across it; faded out with distance, and off glass */
    "    if (amb_dn.w > 0.0 && mat < 0.5) {\n"
    "      vec3 n = normalize(v_vn), nw = vec3(dot(vi0.xyz, n), dot(vi1.xyz, n), dot(vi2.xyz, n));\n"
    "      float wall = abs(nw.y) > 0.7 ? 0.0 : 1.0; vec2 h = nw.xz * inversesqrt(max(dot(nw.xz, nw.xz), 1e-6));\n"
    "      vec2 q = mix(v_wxz, vec2(dot(v_wxz, vec2(-h.y, h.x)), v_wy), wall) / amb_dn.w;\n"
    "      vec2 qx = dFdx(q), qy = dFdy(q), q2 = q * 0.229 + 0.31;\n"
    "      vec2 d1 = textureGrad(detailtex, q, qx, qy).bg, d2 = textureGrad(detailtex, q2, qx * 0.229, qy * 0.229).bg;\n"   /* (blue first in memory) */
    "      float g = mix(d1.x, d1.y, wall) - 0.5 + (mix(d2.x, d2.y, wall) - 0.5) * 0.6;\n"
    "      c *= 1.0 + g * mix(0.6, 0.34, wall) * (1.0 - smoothstep(5.0, 45.0, v_vpos.z)) * (1.0 - sheen); }\n"
    "  }\n"
    /* a texel's sheen (its alpha below one): the world mirrored as Fresnel's law gives, sharper the
       stronger; the sun's glint. Wet ground: darker, and mirrors in pools where the noise dips. */
    "  if (mat < 0.5 && (sheen > 0.003 || amb_up.w > 0.0)) {\n"
    "    vec3 n = normalize(v_vn), Vd = normalize(-v_vpos);\n"
    "    if (amb_up.w > 0.0 && dot(vi1.xyz, n) > 0.6) {\n"
    "      float p = vnoise_s(v_wxz * 0.21) * 0.65 + vnoise_s(v_wxz * 0.83 + 7.0) * 0.35;\n"
    "      float wk = amb_up.w * (0.3 + 0.7 * smoothstep(0.62 - 0.22 * amb_up.w, 0.7 - 0.2 * amb_up.w, 1.0 - p));\n"
    "      c *= 1.0 - 0.35 * wk; sheen = max(sheen, wk * 0.92); }\n"
    "    if (sheen > 0.003) {\n"
    "      float nv = clamp(dot(n, Vd), 0.0, 1.0), R = sheen * (0.08 + 0.92 * pow(1.0 - nv, 4.0));\n"
    "      vec3 Rv = reflect(-Vd, n), Rw = vec3(dot(vi0.xyz, Rv), dot(vi1.xyz, Rv), dot(vi2.xyz, Rv));\n"
    "      float nh = clamp(dot(n, normalize(sunv.xyz + Vd)), 0.0, 1.0);\n"
    "      c = c * (1.0 - R) + env_at(Rw, (1.0 - sheen) * 0.3) * R;\n"
    "      c += sunc.rgb * pow(nh, mix(40.0, 900.0, sheen * sheen)) * sheen * mix(0.25, 3.0, sheen) * sun * sh; } }\n"
    "  float alpha = 1.0;\n"
    "  if (mat > 2.5) {\n"                           /* what shines: the same few vectors for every kind */
    "    vec3 n = normalize(v_vn), Vd = normalize(-v_vpos), L = sunv.xyz;\n"
    "    if (mat > 3.5 && mat < 4.5 && dot(n, Vd) < 0.0) n = -n;\n"
    "    float nh = clamp(dot(n, normalize(L + Vd)), 0.0, 1.0), nv = clamp(dot(n, Vd), 0.0, 1.0);\n"
    "    vec3 Rv = reflect(-Vd, n), Rw = vec3(dot(vi0.xyz, Rv), dot(vi1.xyz, Rv), dot(vi2.xyz, Rv));\n"
    "    float F = 0.045 + 0.955 * pow(1.0 - nv, 5.0);\n"
    "    vec3 glint = vec3(0.0);\n"
    "#ifdef LIGHTS\n"
    "    glint = own_glints(v_vpos, n, Vd, v_lmask, mat > 3.5 && mat < 4.5 ? 180.0 : 70.0);\n"
    "#endif\n"
    "    if (mat < 3.5) {\n"                         /* gloss: solid paint under a clear coat, chrome, plastics */
    "      float lum = dot(alb, vec3(0.3, 0.59, 0.11)), k = 0.35 + 0.65 * smoothstep(0.02, 0.2, lum);\n"   /* black plastic mirrors less */
    "      c = c * (1.0 - F * 0.6) + env_at(Rw, 0.03) * (F * 0.9 + 0.05) * k;\n"
    "      c += sunc.rgb * (pow(nh, 220.0) * 1.6 + pow(nh, 30.0) * 0.12) * sun * sh * k + glint * 0.5 * k;\n"
    "    } else if (mat < 4.5) {\n"                  /* glass: what is behind shows through its tint; the world mirrored
                                                        as Fresnel's law gives, the sun's sharp glint; premultiplied */
    "      float dk = clamp((0.28 - dot(alb, vec3(0.3, 0.59, 0.11))) * 4.0, 0.0, 1.0);\n"
    "      alpha = min(0.34 + 0.55 * dk + 0.6 * F, 0.97);\n"
    "      c = c * (0.34 + 0.55 * dk) + env_at(Rw, 0.0) * (0.06 + 0.9 * F) + sunc.rgb * pow(nh, 600.0) * 4.0 * sun * sh + glint * 0.8;\n"
    "    } else if (mat < 6.5) {\n"                  /* metallic and pearl paint: flakes under a clear coat */
    "      vec3 e0 = env_at(Rw, 0.0), e1 = env_at(Rw, 0.12);\n"
    "      c = c * (0.62 + 0.45 * nv) + alb * e1 * (0.35 + 0.35 * nv);\n"   /* the flakes: the world, coloured and blurred */
    "      c = c * (1.0 - F * 0.7) + e0 * (F + 0.06);\n"                   /* the coat: the world, sharp */
    "      c += sunc.rgb * (pow(nh, 400.0) * 2.2 + pow(nh, 22.0) * 0.4 * alb + pow(nh, 6.0) * 0.06) * sun * sh + glint * (0.5 + alb);\n"
    "      if (mat > 5.5) c += pow(1.0 - nv, 2.2) * vec3(0.05, 0.03, 0.085) * (0.35 + 0.65 * sun);\n"   /* pearl: violet at the edges */
    "    } else if (mat < 7.5) { c = alb; alpha = 0.0; }\n"   /* glow: its colour added to what is behind */
    "    else { c = vec3(0.0); alpha = alb.r; }\n"   /* shade: what is behind, darkened */
    "  }\n"
    "  if (mat < 6.5) c = graded(c);\n"
    "  o = fogged(c, alpha, v_wxz); }\n"
    "#endif\n"
    "#endif\n";

/* the last pass: a texture over the whole target (flip -1: into a texture of ours, 1: onto the window, whose
 * rows OpenGL counts from the bottom); swap: a CPU frame's bytes, blue first */
static const char vsblit_src[] =
    "precision highp float;\n"
    "uniform float flip; out vec2 v_uv;\n"
    "void main() { vec2 uv = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = uv;\n"
    "  gl_Position = vec4(uv.x * 2.0 - 1.0, (1.0 - uv.y * 2.0) * flip, 0.0, 1.0); }\n";
/* the glass's blur: one way, nine taps (five reads between texels), as wide as the backdrop's quarter size wants */
static const char vsblur_src[] =
    "precision highp float;\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 uv = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = uv;\n"
    "  gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0); }\n";
static const char fsblur_src[] =
    "precision mediump float;\n"
    "uniform sampler2D src; uniform highp vec2 dir; in highp vec2 v_uv; out vec4 o;\n"
    "void main() { vec3 c = texture(src, v_uv).rgb * 0.2270;\n"
    "  c += (texture(src, v_uv + dir * 1.3846).rgb + texture(src, v_uv - dir * 1.3846).rgb) * 0.3162;\n"
    "  c += (texture(src, v_uv + dir * 3.2308).rgb + texture(src, v_uv - dir * 3.2308).rgb) * 0.0703;\n"
    "  o = vec4(c, 1.0); }\n";
static const char fsblit_src[] =
    "precision mediump float;\n"
    "uniform sampler2D src; uniform float swap; in highp vec2 v_uv; out vec4 o;\n"
    "void main() { vec3 c = texture(src, v_uv).rgb; o = vec4(swap > 0.5 ? c.bgr : c, 1.0); }\n";

/* ---------------------------------------------------------------- state */
int tough_gpu, tough_gpu_ready;
const char *tough_gpu_name = "CPU";
int tough_msaa = 2;                                  /* a phone's pixels are small: two samples by default here */
int tough_shadow_size = 1024;                        /* and a smaller shadow map */
int tough_wireframe, gpu_draw_calls;
int tough_gpu_profile;
f32 tough_gpu_ms[GPU_MARKS];
int tough_upload_us = 6000;
void (*gpu_gles_log)(const char *line);              /* a test's ear: what went wrong, in words */

static void *egl_dpy, *egl_cfg, *egl_ctx, *egl_pbuf, *egl_surf, *egl_window;
static int egl_visual, egl_surfaceless, vsync_now = -1, lost_tries;
static u32 ctx_gen = 1;                              /* which context this is: GPU copies of another one are made again */
static int es31, revz, has_aniso, has_ms_tex, max_tex, msaa_best = 1;
static f32 max_aniso;
static char gpu_name[128];

enum { U_ATLAS, U_SCREEN, U_MESH, U_SHADOW, U_ATLAS_LIN, U_BLIT, U_WORK, U_DETAIL, U_BACKDROP, U_BACKHALF };   /* texture units; U_WORK: for making textures */
enum { P_2D, P_BLIT, P_BLUR, P_SHADOW, P_WATER, P_WATER_S, P_3D, P_3D_S, P_3D_L, P_3D_SL, PROGRAMS };
/* every OpenGL name we hold: forgotten together when the context is lost */
static struct {
    u32 prog[PROGRAMS], ubo, quad_vb, quad_vao, inst_vb, empty_vao, smp_near, smp_lin;
    u32 rt_tex, rt_fbo, depth_rb, ms_fbo, ms_color, ms_depth, shadow_tex, shadow_fbo, atlas_tex, screen_tex;
    i32 u_flip, u_swap, u_casc, u_dir, u_glight;
    u32 bd_tex[3], bd_fbo[3];                        /* the glass's backdrop: half size, then two of a quarter */
} G;
static int bd_w, bd_h;
static u8 prog_tried[PROGRAMS];
static int rt_w, rt_h, rt_samples, ms_on, ms_valid, rt_valid;
static int shadow_made, shadow_casc = -1, glass_pass, water_pass;
static int screen_w, screen_h;
static int atlas_size, atlas_x, atlas_y, atlas_row, atlas_gen = 1, atlas_over, atlas_grow;
static int view_x, view_y, view_w, view_h;           /* the window's part the frame is shown in (0 wide: all of it) */
static int frame_w, frame_h, frame_open, depth_clean, draws_now;
static int p3d, pwater;                              /* this frame's programs */
static usize quad_cap, quad_at;
static int inst_ok;
/* what OpenGL was last told, so that it is told only what changes */
static u32 cur_prog, cur_vao, cur_fbo = ~0u, cur_tex;
static int cur_unit = -1, cur_blend = -1, cur_depth = -1, cur_cull = -1, cur_vw, cur_vh;
static i64 upload_spent;
static int upload_deferred, upload_deferred_last;

static void say(const char *a, const char *b) {
    char line[600];
    usize n = str_len(a), k = b ? str_len(b) : 0;
    if (n > 80) n = 80;
    if (k > sizeof line - n - 1) k = sizeof line - n - 1;
    mem_copy(line, a, n);
    if (k) mem_copy(line + n, b, k);
    line[n + k] = 0;
    if (gpu_gles_log) gpu_gles_log(line);
#ifdef __ANDROID__
    static int (*log_write)(int prio, const char *tag, const char *text);
    static int tried;
    if (!tried) {                                    /* the system's log (adb logcat -s tough), loaded as all else here */
        tried = 1;
        void *lib = dlopen("liblog.so", 2);
        if (lib) log_write = (int (*)(int, const char *, const char *))dlsym(lib, "__android_log_write");
    }
    if (log_write) log_write(4 /* INFO */, "tough", line);
#endif
}

static int has_word(const char *list, const char *word) {   /* a name in a list of names with spaces between */
    usize n = str_len(word);
    for (const char *p = list; p && *p;) {
        const char *e = p;
        while (*e && *e != ' ') e++;
        if ((usize)(e - p) == n) {
            usize i = 0;
            while (i < n && p[i] == word[i]) i++;
            if (i == n) return 1;
        }
        p = *e ? e + 1 : e;
    }
    return 0;
}

/* ---------------------------------------------------------------- the libraries */
static int load_libs(void) {
#ifdef __ANDROID__
    void *egl = dlopen("libEGL.so", 2), *gl = dlopen("libGLESv3.so", 2);
    if (!gl) gl = dlopen("libGLESv2.so", 2);         /* the same library on a phone, under its older name */
#else                                                /* a test on a desktop's Linux (engine/test) */
    void *egl = dlopen("libEGL.so.1", 2), *gl = dlopen("libGLESv2.so.2", 2);
#endif
    if (!egl || !gl) return 0;
#define X(r, n, a) if (!(egl##n = (r (*) a)dlsym(egl, "egl" #n))) return 0;
    EGL_FUNCS(X)
#undef X
#define X(r, n, a) if (!(gl##n = (r (*) a)dlsym(gl, "gl" #n)) && !(gl##n = (r (*) a)eglGetProcAddress("gl" #n))) return 0;
    GL_FUNCS(X)
#undef X
#define X(r, n, a) if (!(gl##n = (r (*) a)dlsym(gl, "gl" #n))) gl##n = (r (*) a)eglGetProcAddress("gl" #n);
    GL_MORE(X)
#undef X
    return 1;
}

/* ---------------------------------------------------------------- EGL: the display, the context, the window
 * The context is made current on a surface of its own (a 1 x 1 pbuffer, or none where EGL allows that), so
 * that it lives while the window is away: a phone takes the window when the game is put aside, and gives
 * another when it is back. */
static void rest(void) {                             /* current without a window */
    if (!eglMakeCurrent(egl_dpy, egl_pbuf, egl_pbuf, egl_ctx) && !egl_pbuf && !egl_surfaceless) say("EGL: no surface to rest on", 0);
}

static int context_make(void) {
    static const i32 ctx_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, pb_attr[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    egl_ctx = eglCreateContext(egl_dpy, egl_cfg, 0, ctx_attr);
    if (!egl_ctx) { say("EGL: no ES 3 context, error ", str_int(eglGetError())); return 0; }
    egl_pbuf = eglCreatePbufferSurface(egl_dpy, egl_cfg, pb_attr);
    if (!egl_pbuf && !egl_surfaceless) { say("EGL: no pbuffer for the context to rest on, error ", str_int(eglGetError())); return 0; }
    if (eglMakeCurrent(egl_dpy, egl_pbuf, egl_pbuf, egl_ctx)) return 1;
    say("EGL: the context would not be made current, error ", str_int(eglGetError()));
    return 0;
}

static void context_drop(void) {
    if (!egl_dpy) return;
    eglMakeCurrent(egl_dpy, 0, 0, 0);
    if (egl_surf) eglDestroySurface(egl_dpy, egl_surf);
    if (egl_pbuf) eglDestroySurface(egl_dpy, egl_pbuf);
    if (egl_ctx) eglDestroyContext(egl_dpy, egl_ctx);
    egl_surf = egl_pbuf = egl_ctx = 0;
}

static int egl_up(void) {
    egl_dpy = eglGetDisplay(0);
    if (!egl_dpy || !eglInitialize(egl_dpy, 0, 0)) { say("EGL: no display", 0); return 0; }
    eglBindAPI(EGL_OPENGL_ES_API);
    egl_surfaceless = has_word(eglQueryString(egl_dpy, EGL_EXTENSIONS), "EGL_KHR_surfaceless_context");
#ifdef __ANDROID__
    i32 surfaces = EGL_WINDOW_BIT | EGL_PBUFFER_BIT;
#else
    i32 surfaces = EGL_PBUFFER_BIT;
#endif
    void *cfgs[64];
    i32 n = 0;
    for (int tries = 0; tries < 2 && n <= 0; tries++) {   /* with a pbuffer to rest on; else a window's alone */
        i32 attr[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, tries && egl_surfaceless ? EGL_WINDOW_BIT : surfaces,
                      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        if (!eglChooseConfig(egl_dpy, attr, cfgs, 64, &n)) n = 0;
    }
    egl_cfg = 0;
    /* the plainest: 8 bits a colour and no more (EGL lists deeper ones first), no depth of its own - the frame
     * is drawn in a target of ours - and no alpha where there is such a one */
    for (int pass = 0; pass < 2 && !egl_cfg; pass++)
        for (i32 i = 0; i < n && !egl_cfg; i++) {
            i32 r = 0, g = 0, b = 0, a = 0;
            eglGetConfigAttrib(egl_dpy, cfgs[i], EGL_RED_SIZE, &r);
            eglGetConfigAttrib(egl_dpy, cfgs[i], EGL_GREEN_SIZE, &g);
            eglGetConfigAttrib(egl_dpy, cfgs[i], EGL_BLUE_SIZE, &b);
            eglGetConfigAttrib(egl_dpy, cfgs[i], EGL_ALPHA_SIZE, &a);
            if (r == 8 && g == 8 && b == 8 && (pass || a == 0)) egl_cfg = cfgs[i];
        }
    if (!egl_cfg) { say("EGL: no ES 3 config with 8 bits a colour; configs looked at: ", str_int(n)); return 0; }
    eglGetConfigAttrib(egl_dpy, egl_cfg, EGL_NATIVE_VISUAL_ID, &egl_visual);
    return context_make();
}

/* ---------------------------------------------------------------- small things */
static void use_program(u32 p) { if (p != cur_prog) glUseProgram(cur_prog = p); }
static void use_vao(u32 v) { if (v != cur_vao) glBindVertexArray(cur_vao = v); }
static void use_fbo(u32 f) { if (f != cur_fbo) glBindFramebuffer(GL_FRAMEBUFFER, cur_fbo = f); }
static void use_unit(int u) { if (u != cur_unit) glActiveTexture(GL_TEXTURE0 + (u32)(cur_unit = u)); }
static void use_viewport(int w, int h) { if (w != cur_vw || h != cur_vh) glViewport(0, 0, cur_vw = w, cur_vh = h); }
static void set_blend(int on) { if (on != cur_blend) { if ((cur_blend = on)) glEnable(GL_BLEND); else glDisable(GL_BLEND); } }
static void set_cull(int on) { if (on != cur_cull) { if ((cur_cull = on)) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); } }
/* 0: no depth, 1: tested and written, 2: tested only (glass) */
static void set_depth(int d) {
    if (d == cur_depth) return;
    if (d && cur_depth <= 0) glEnable(GL_DEPTH_TEST);
    if (!d) glDisable(GL_DEPTH_TEST);
    if (d) glDepthMask(d == 1);
    cur_depth = d;
}
static void tex_at(int unit, u32 tex) { use_unit(unit); glBindTexture(GL_TEXTURE_2D, tex); }

static u32 shader(u32 type, const char *defs, const char *body) {
    const char *text[3] = {"#version 300 es\n", defs, body};
    u32 s = glCreateShader(type);
    i32 ok = 0;
    glShaderSource(s, 3, text, 0);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok) return s;
    char log[400];
    log[0] = 0;
    glGetShaderInfoLog(s, sizeof log, 0, log);
    say("shader: ", log);
    glDeleteShader(s);
    return 0;
}

static u32 program(const char *defs, const char *vs, const char *fs) {
    u32 v = shader(GL_VERTEX_SHADER, defs, vs), f = v ? shader(GL_FRAGMENT_SHADER, defs, fs) : 0, p = 0;
    i32 ok = 0;
    if (v && f) {
        p = glCreateProgram();
        glAttachShader(p, v);
        glAttachShader(p, f);
        glLinkProgram(p);
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[400];
            log[0] = 0;
            glGetProgramInfoLog(p, sizeof log, 0, log);
            say("program: ", log);
            glDeleteProgram(p);
            p = 0;
        }
    }
    if (v) glDeleteShader(v);
    if (f) glDeleteShader(f);
    if (!p) return 0;
    u32 block = glGetUniformBlockIndex(p, "P");
    if (block != 0xFFFFFFFFu) glUniformBlockBinding(p, block, 0);
    use_program(p);                                  /* its textures' units, said once */
    static const char *const smp[] = {"atlas", "screen", "meshtex", "shadowmap", "atlas_lin", "src", "work", "detailtex",
                                      "backdrop", "backhalf"};
    for (int i = 0; i < 10; i++) {
        i32 at = glGetUniformLocation(p, smp[i]);
        if (at >= 0) glUniform1i(at, i);
    }
    return p;
}

/* a program of the 3D text, made when a frame first needs it (0: the driver would not take it) */
static u32 prog3d(int which) {
    static const char *const defs[PROGRAMS] = {0, 0, 0, "#define SHADOW_PASS\n", "#define WATER\n", "#define WATER\n#define SHADOWS\n", "",
                                                "#define SHADOWS\n", "#define LIGHTS\n", "#define SHADOWS\n#define LIGHTS\n"};
    if (!G.prog[which] && !prog_tried[which]) {
        char d[96];
        usize n = 0, k = str_len(defs[which]);
        if (revz) { mem_copy(d, "#define REVZ\n", 13); n = 13; }
        mem_copy(d + n, defs[which], k + 1);
        prog_tried[which] = 1;
        G.prog[which] = program(d, vs3d_src, fs3d_src);
        if (which == P_SHADOW && G.prog[which]) G.u_casc = glGetUniformLocation(G.prog[which], "casc");
    }
    return G.prog[which];
}

/* everything the context holds that is not a mesh's or an image's: made at the start, and again in a new context */
static int objects_make(void) {
    mem_set(&G, 0, sizeof G);
    mem_set(prog_tried, 0, sizeof prog_tried);
    cur_prog = cur_vao = cur_tex = 0;
    cur_fbo = ~0u;
    cur_unit = cur_blend = cur_depth = cur_cull = -1;
    cur_vw = cur_vh = 0;
    rt_w = rt_h = shadow_made = screen_w = screen_h = atlas_size = 0;
    ms_on = ms_valid = rt_valid = frame_open = 0;
    quad_cap = quad_at = 0;
    inst_ok = 0;
    vsync_now = -1;
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    i32 major = 0, minor = 0, n = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3) { say("OpenGL ES: older than 3.0, version ", str_int(major)); return 0; }
    es31 = (major > 3 || minor >= 1) && glBindVertexBuffer && glVertexAttribFormat && glVertexAttribBinding && glVertexBindingDivisor && !plat_has_arg("--es30");
    revz = has_word(ext, "GL_EXT_clip_control") && glClipControlEXT && !plat_has_arg("--noclipcontrol");
    has_aniso = has_word(ext, "GL_EXT_texture_filter_anisotropic");
    has_ms_tex = has_word(ext, "GL_EXT_multisampled_render_to_texture") && glFramebufferTexture2DMultisampleEXT &&
                 glRenderbufferStorageMultisampleEXT && !plat_has_arg("--msblit");
    max_aniso = 1;
    if (has_aniso) glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &max_aniso);
    if (max_aniso > 4) max_aniso = 4;                /* four is most of what there is to gain; Direct3D takes eight */
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    glGetIntegerv(GL_MAX_SAMPLES, &n);               /* (the extension's MAX_SAMPLES_EXT is the same number, 0x8D57; 0x9135 is
                                                        PowerVR's own, and an error on every other GPU) */
    msaa_best = n >= 8 ? 8 : n >= 4 ? 4 : n >= 2 ? 2 : 1;
    const char *r = (const char *)glGetString(GL_RENDERER);
    usize k = r ? str_len(r) : 0;
    if (k > sizeof gpu_name - 1) k = sizeof gpu_name - 1;
    if (k) mem_copy(gpu_name, r, k);
    gpu_name[k] = 0;

    G.prog[P_2D] = program("", vs2d_src, fs2d_src);
    G.prog[P_BLIT] = program("", vsblit_src, fsblit_src);
    if (!G.prog[P_2D] || !G.prog[P_BLIT] || !prog3d(P_3D)) { say("OpenGL ES: a shader the driver would not take (see above); the GPU is ", gpu_name); return 0; }
    G.prog[P_BLUR] = program("", vsblur_src, fsblur_src);   /* (without it: glass with no copy of the frame) */
    if (G.prog[P_BLUR]) G.u_dir = glGetUniformLocation(G.prog[P_BLUR], "dir");
    G.u_glight = glGetUniformLocation(G.prog[P_2D], "glight");
    G.u_flip = glGetUniformLocation(G.prog[P_BLIT], "flip");
    G.u_swap = glGetUniformLocation(G.prog[P_BLIT], "swap");

    glDisable(GL_DITHER);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);     /* premultiplied alpha everywhere */
    glCullFace(GL_BACK);                             /* our front faces are clockwise on the screen: turned over, as OpenGL likes them */
    if (revz) glClipControlEXT(GL_LOWER_LEFT_EXT, GL_ZERO_TO_ONE_EXT);
    glDepthFunc(revz ? GL_GREATER : GL_LESS);
    glClearDepthf(revz ? 0.0f : 1.0f);
    glClearColor(0, 0, 0, 1);

    u32 b[3], v[2], s[2];
    glGenBuffers(3, b);
    glGenVertexArrays(2, v);
    glGenSamplers(2, s);
    G.ubo = b[0]; G.quad_vb = b[1]; G.inst_vb = b[2];
    G.quad_vao = v[0]; G.empty_vao = v[1];
    G.smp_near = s[0]; G.smp_lin = s[1];
    for (int i = 0; i < 2; i++) {
        u32 f = i ? GL_LINEAR : GL_NEAREST;
        glSamplerParameteri(s[i], GL_TEXTURE_MIN_FILTER, (i32)f);
        glSamplerParameteri(s[i], GL_TEXTURE_MAG_FILTER, (i32)f);
        glSamplerParameteri(s[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(s[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindSampler(U_ATLAS, G.smp_near);
    glBindSampler(U_SCREEN, G.smp_near);
    glBindSampler(U_ATLAS_LIN, G.smp_lin);
    glBindSampler(U_BACKDROP, G.smp_lin);
    glBindSampler(U_BACKHALF, G.smp_lin);
    glBindBuffer(GL_UNIFORM_BUFFER, G.ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(GpuParams) + 48, 0, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, G.ubo);
    glBindBuffer(GL_ARRAY_BUFFER, G.inst_vb);
    glBufferData(GL_ARRAY_BUFFER, sizeof(GpuInstance), 0, GL_STREAM_DRAW);
    use_vao(G.quad_vao);                             /* the quads' layout: GpuQuadVertex */
    glBindBuffer(GL_ARRAY_BUFFER, G.quad_vb);
    for (u32 i = 0; i < 5; i++) glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 2, GL_FLOAT, 0, 40, (void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, 40, (void *)8);
    glVertexAttribPointer(2, 4, GL_FLOAT, 0, 40, (void *)16);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 1, 40, (void *)32);
    glVertexAttribIPointer(4, 1, GL_UNSIGNED_INT, 40, (void *)36);
    u32 err = glGetError();                          /* (1280: a name the driver does not know, 1281: a value, 1282: not now, 1285: no memory) */
    if (err) say("OpenGL ES: an error while the GPU's things were made, ", str_int(err));
    return err == 0;
}

/* a lost context: a new one, the window's surface again; GPU copies follow as they are drawn */
static int context_again(void) {
    void *win = egl_window;
    say("EGL: the context was lost, making another", 0);
    context_drop();
    ctx_gen++;
    atlas_gen++;
    atlas_x = atlas_y = atlas_row = atlas_over = 0;
    if (!context_make() || !objects_make()) { context_drop(); return 0; }
    return win ? gpu_gles_window(win) : 1;
}

#ifdef __ANDROID__
i32 ANativeWindow_setBuffersGeometry(void *w, i32 width, i32 height, i32 format);
#endif

/* The platform's word that the window is another one, or gone (0). The game's thread calls it, between
 * frames. 0: this window could not be drawn on (the platform goes back to the CPU's way). */
int gpu_gles_window(void *window) {
    if (!egl_ctx) return 0;
    if (egl_surf) {
        rest();
        eglDestroySurface(egl_dpy, egl_surf);
        egl_surf = 0;
    }
    egl_window = window;
    if (!window) return 1;
#ifdef __ANDROID__
    ANativeWindow_setBuffersGeometry(window, 0, 0, egl_visual);   /* its buffers in the format the context draws */
    egl_surf = eglCreateWindowSurface(egl_dpy, egl_cfg, window, 0);
#else                                                /* a test: the "window" is a pbuffer of the size packed in the pointer */
    i32 pb[] = {EGL_WIDTH, (i32)((usize)window >> 16), EGL_HEIGHT, (i32)((usize)window & 0xFFFF), EGL_NONE};
    egl_surf = eglCreatePbufferSurface(egl_dpy, egl_cfg, pb);
#endif
    if (!egl_surf) { say("EGL: no surface for the window", 0); egl_window = 0; return 0; }
    if (!eglMakeCurrent(egl_dpy, egl_surf, egl_surf, egl_ctx)) {
        if (eglGetError() == EGL_CONTEXT_LOST && lost_tries++ < 3) return context_again();
        eglDestroySurface(egl_dpy, egl_surf);
        egl_surf = egl_window = 0;
        rest();
        return 0;
    }
    lost_tries = 0;
    vsync_now = -1;
    cur_fbo = ~0u;
    return 1;
}

/* where in the window the frame is shown, in its pixels from the top left: the rest is black (the notch) */
void gpu_gles_view(int x, int y, int w, int h) { view_x = x; view_y = y; view_w = w; view_h = h; }

int gpu_init(void *window) {
    if (!load_libs()) { say("GPU: libEGL or libGLESv3 is not there, or lacks a function; the CPU draws", 0); return 0; }
    if (!egl_up() || !objects_make() || (window && !gpu_gles_window(window))) {   /* (each has said why) */
        context_drop();
        say("GPU: not to be had; the CPU draws", 0);
        return 0;
    }
    gpu_volume_ready = 1;
    tough_gpu_name = gpu_name[0] ? gpu_name : "GPU OpenGL ES";
    say("GPU: ", tough_gpu_name);
    say(revz ? "depth: reversed, float" : "depth: 24 bits", es31 ? ", ES 3.1" : ", ES 3.0");
    say("smooth edges: ", msaa_best < 2 ? "none" : has_ms_tex ? "resolved by the GPU as it draws" : "renderbuffers and a blit");
    return 1;
}

void gpu_mark(int id) { (void)id; }                  /* GPU timing: not with OpenGL ES yet */
int gpu_msaa_max(void) { return msaa_best; }
int gpu_uploads_deferred(void) { return upload_deferred_last; }
int gpu_light_grid(const GpuLightGrid *g) { (void)g; return 0; }   /* the nearest G3D_LIGHTS instead */
void gpu_scene_end(void) {}                          /* clipped at white, as drawn */

/* ---------------------------------------------------------------- the targets */
static u32 renderbuffer(int samples, u32 format, int w, int h) {
    u32 rb;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    if (samples > 1 && has_ms_tex) glRenderbufferStorageMultisampleEXT(GL_RENDERBUFFER, samples, format, w, h);
    else if (samples > 1) glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, format, w, h);
    else glRenderbufferStorage(GL_RENDERBUFFER, format, w, h);
    return rb;
}

/* The frame's target: a texture of the render size and its depth. With smooth edges, either the texture
 * itself takes the samples while it is drawn (the GPU resolves each tile as it stores it: nothing more is
 * kept), or multisampled renderbuffers that are resolved into it with a blit. */
static void ensure_target(int w, int h) {
    int samples = 1;
    while (samples * 2 <= tough_msaa && samples * 2 <= msaa_best) samples *= 2;
    if (G.rt_tex && w == rt_w && h == rt_h && samples == rt_samples) return;
    u32 depth_fmt = revz ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24;
    for (;;) {
        if (G.rt_tex) glDeleteTextures(1, &G.rt_tex);
        if (G.rt_fbo) glDeleteFramebuffers(1, &G.rt_fbo);
        if (G.ms_fbo) glDeleteFramebuffers(1, &G.ms_fbo);
        u32 rbs[3] = {G.depth_rb, G.ms_color, G.ms_depth};
        glDeleteRenderbuffers(3, rbs);               /* (a name of 0 is passed over) */
        G.rt_tex = G.rt_fbo = G.ms_fbo = G.depth_rb = G.ms_color = G.ms_depth = 0;
        rt_w = w; rt_h = h; rt_samples = samples;
        ms_on = ms_valid = rt_valid = 0;
        glGenTextures(1, &G.rt_tex);
        tex_at(U_WORK, G.rt_tex);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
        glGenFramebuffers(1, &G.rt_fbo);
        use_fbo(G.rt_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.rt_tex, 0);
        if (samples == 1) {
            G.depth_rb = renderbuffer(1, depth_fmt, w, h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, G.depth_rb);
            return;
        }
        glGenFramebuffers(1, &G.ms_fbo);
        use_fbo(G.ms_fbo);
        if (has_ms_tex) glFramebufferTexture2DMultisampleEXT(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.rt_tex, 0, samples);
        else {
            G.ms_color = renderbuffer(samples, GL_RGBA8, w, h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, G.ms_color);
        }
        G.ms_depth = renderbuffer(samples, depth_fmt, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, G.ms_depth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) { ms_on = 1; return; }
        if (has_ms_tex) has_ms_tex = 0;              /* this GPU will not: the other way, */
        else { samples = 1; msaa_best = 1; }         /* then plain */
    }
}

/* the shadow map: two cascades side by side, 16 bits of depth (the comparison's own margin is far wider
 * than their step), read back with the GPU's comparing filter; made again when tough_shadow_size changes */
static void ensure_shadow_map(void) {
    int size = tough_shadow_size <= 1024 ? 1024 : tough_shadow_size >= 4096 ? 4096 : 2048;
    while (size * 2 > max_tex && size > 256) size /= 2;
    if (shadow_made == size && G.shadow_tex) return;
    if (G.shadow_tex) glDeleteTextures(1, &G.shadow_tex);
    if (G.shadow_fbo) glDeleteFramebuffers(1, &G.shadow_fbo);
    shadow_made = size;
    glGenTextures(1, &G.shadow_tex);
    tex_at(U_SHADOW, G.shadow_tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT16, size * 2, size);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenFramebuffers(1, &G.shadow_fbo);
    use_fbo(G.shadow_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, G.shadow_tex, 0);
    u32 none = 0;
    glDrawBuffers(1, &none);
    glReadBuffer(0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, &G.shadow_fbo);
        G.shadow_fbo = 0;
    }
}

int gpu_shadows_ready(void) {
    if (!egl_ctx) return 0;
    ensure_shadow_map();
    return G.shadow_fbo && prog3d(P_SHADOW) && prog3d(P_3D_S);
}

/* a texture over the whole of the target bound now */
static void blit(u32 tex, f32 flip, int swap, int smooth) {
    use_program(G.prog[P_BLIT]);
    glUniform1f(G.u_flip, flip);
    glUniform1f(G.u_swap, (f32)swap);
    tex_at(U_BLIT, tex);
    glBindSampler(U_BLIT, smooth ? G.smp_lin : G.smp_near);
    set_blend(0);
    set_depth(0);
    set_cull(0);
    use_vao(G.empty_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* the frame as a plain texture (rt_tex), once, when it is to be shown or read; what was only for drawing it
 * - the depth, the samples - is given up by name, so that a tile-based GPU never stores it */
static void resolve_frame(void) {
    static const u32 both[2] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT}, depth[1] = {GL_DEPTH_ATTACHMENT};
    if (!frame_open) return;
    frame_open = 0;
    if (ms_on && !has_ms_tex) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, G.ms_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.rt_fbo);
        glBlitFramebuffer(0, 0, rt_w, rt_h, 0, 0, rt_w, rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 2, both);
        cur_fbo = ~0u;
        ms_valid = 0;
    } else {
        use_fbo(ms_on ? G.ms_fbo : G.rt_fbo);
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, depth);
    }
    rt_valid = 1;
}

/* The frame's target bound, at its first draw (after the sun's passes, so that the frame is one pass). v, n:
 * the quads about to be drawn, if that is what comes first: when they begin with one that covers the whole
 * screen (gfx_clear, a sky) the last frame is not wanted, and the target is cleared instead of fetched. A
 * frame that does not, draws over the last one, as with the other renderers. */
static void frame_target(const GpuQuadVertex *v, int n) {
    if (frame_open) {
        use_fbo(ms_on ? G.ms_fbo : G.rt_fbo);
        use_viewport(frame_w, frame_h);
        return;
    }
    frame_open = 1;
    int whole = n >= 6 && (v[0].mode == 0 || v[0].mode == 5) && v[0].x <= 0 && v[0].y <= 0 && v[4].x >= (f32)frame_w && v[4].y >= (f32)frame_h;
    for (int i = 0; i < 6 && whole; i++) whole = v[i].mode == 5 || v[i].color >> 24 == 255;
    use_fbo(ms_on ? G.ms_fbo : G.rt_fbo);
    use_viewport(frame_w, frame_h);
    set_depth(1);                                    /* (a clear of the depth needs its mask on) */
    glClear(whole ? GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT : GL_DEPTH_BUFFER_BIT);
    depth_clean = 1;
    if (!whole && ms_on && !has_ms_tex && !ms_valid && rt_valid) blit(G.rt_tex, -1, 0, 0);   /* the samples were given up: the last frame back under this one */
    ms_valid = ms_on;
}

static u32 mesh_texture(Image *img);
void gpu_frame(int w, int h, const GpuParams *p) {
    if (!egl_ctx) return;
    upload_deferred_last = upload_deferred;
    upload_deferred = 0;
    upload_spent = 0;
    /* Pictures go into the atlas one after another and only leave when it starts over. Starting over when it runs
     * out in the middle of a frame drops that frame's late pictures (a flicker); so it starts over between frames,
     * as soon as it is three quarters full: a frame's own pictures then always fit. */
    if (atlas_size > 0 && (atlas_y + atlas_row) * 4 > atlas_size * 3) atlas_over = 1;
    if (atlas_over) {                                /* it ran out: started over, larger if it may be */
        if (atlas_grow && atlas_size * 2 <= max_tex && atlas_size < 4096) atlas_size = -atlas_size * 2;   /* (< 0: to be made) */
        atlas_over = atlas_grow = 0;
        atlas_x = atlas_y = atlas_row = 0;
        atlas_gen++;
        gpu_atlas_fill = 0;
    }
    resolve_frame();                                 /* a frame drawn and never shown (gfx_flush in the middle of one) */
    ensure_target(w, h);
    frame_w = w;
    frame_h = h;
    gpu_draw_calls = draws_now;                      /* the frame before's */
    draws_now = 0;
    if (g3d_detail_img) { u32 dt = mesh_texture(g3d_detail_img); if (dt) tex_at(U_DETAIL, dt); }   /* the grain (g3d_detail) */
    struct { GpuParams p; f32 shk[4], sho[4], sunv[4]; } u;
    u.p = *p;
    u.p.hdr[0] = u.p.hdr[1] = 1;                     /* clipped at white */
    u.p.hdr[3] = 0;
    f32 d[3], l0 = 0, l1 = 0, f0 = 0, f1 = 0, bank = 0;
    for (int i = 0; i < 3; i++) {
        d[i] = p->sc[0][i] - p->sc[1][i];
        l0 += p->sr[0][i] * p->sr[0][i]; l1 += p->sr[1][i] * p->sr[1][i];
        f0 += p->sf[0][i] * p->sf[0][i]; f1 += p->sf[1][i] * p->sf[1][i];
    }
    u.shk[0] = u.shk[1] = l0 > 0 ? tough_sqrtf(l1 / l0) : 1;
    u.shk[2] = f0 > 0 ? tough_sqrtf(f1 / f0) : 1;
    u.sho[0] = p->sr[1][0] * d[0] + p->sr[1][1] * d[1] + p->sr[1][2] * d[2];
    u.sho[1] = p->su[1][0] * d[0] + p->su[1][1] * d[1] + p->su[1][2] * d[2];
    u.sho[2] = p->sf[1][0] * d[0] + p->sf[1][1] * d[1] + p->sf[1][2] * d[2];
    for (int i = 0; i < G3D_FOG_BANKS; i++) if (p->fbank[i][2] > p->fbank[i][0]) bank = 1;
    u.shk[3] = bank;
    u.sho[3] = 0;
    f32 s[3], sl = 0;                                /* the sun's way in view space: the rotation's transpose */
    for (int i = 0; i < 3; i++) {
        s[i] = p->vi0[i] * p->lightw[0] + p->vi1[i] * p->lightw[1] + p->vi2[i] * p->lightw[2];
        sl += s[i] * s[i];
    }
    sl = sl > 0 ? tough_sqrtf(sl) : 1;
    for (int i = 0; i < 3; i++) u.sunv[i] = s[i] / sl;
    u.sunv[3] = 0;
    glBindBuffer(GL_UNIFORM_BUFFER, G.ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof u, &u, GL_DYNAMIC_DRAW);
    int sh = p->shadows > 0.5f && G.shadow_fbo && shadow_made, li = p->nl[0] > 0.5f;
    p3d = sh && li && prog3d(P_3D_SL) ? P_3D_SL : sh && prog3d(P_3D_S) ? P_3D_S : li && prog3d(P_3D_L) ? P_3D_L : P_3D;
    pwater = sh ? P_WATER_S : P_WATER;
    if (quad_cap) {                                  /* the quads' buffer: a fresh one, the GPU may still read the last */
        glBindBuffer(GL_ARRAY_BUFFER, G.quad_vb);
        glBufferData(GL_ARRAY_BUFFER, (gl_word)quad_cap, 0, GL_STREAM_DRAW);
    }
    quad_at = 0;
    shadow_casc = -1;
    glass_pass = water_pass = 0;
}

/* ---------------------------------------------------------------- the glass's backdrop
 * The frame as it stands, made a half and a quarter of its size (the GPU's own filter, two halvings) and the quarter
 * blurred both ways: what every gfx_glass of the frame bends and frosts. Once a frame (gfx.c asks): on a phone's GPU it
 * stores the frame drawn so far and takes it up again, which is a cost. */
static void backdrop_make(void) {
    int w = (rt_w + 1) / 2, h = (rt_h + 1) / 2, qw = (rt_w + 3) / 4, qh = (rt_h + 3) / 4;
    if (G.bd_tex[0] && bd_w == rt_w && bd_h == rt_h) return;
    if (G.bd_tex[0]) { glDeleteTextures(3, G.bd_tex); glDeleteFramebuffers(3, G.bd_fbo); }
    glGenTextures(3, G.bd_tex);
    glGenFramebuffers(3, G.bd_fbo);
    for (int i = 0; i < 3; i++) {
        tex_at(U_WORK, G.bd_tex[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, i ? qw : w, i ? qh : h);
        use_fbo(G.bd_fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, G.bd_tex[i], 0);
        use_viewport(i ? qw : w, i ? qh : h);
        glClear(GL_COLOR_BUFFER_BIT);                /* (never read as garbage) */
    }
    bd_w = rt_w; bd_h = rt_h;
}

int gpu_backdrop(void) {
    if (!egl_ctx || !G.prog[P_BLUR]) return 0;
    frame_target(0, 0);
    backdrop_make();
    int w = (rt_w + 1) / 2, h = (rt_h + 1) / 2, qw = (rt_w + 3) / 4, qh = (rt_h + 3) / 4;
    if (ms_on && !has_ms_tex) {                      /* the samples into rt_tex first; they stay, the frame goes on */
        glBindFramebuffer(GL_READ_FRAMEBUFFER, G.ms_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.rt_fbo);
        glBlitFramebuffer(0, 0, rt_w, rt_h, 0, 0, rt_w, rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, G.rt_fbo);   /* (a texture that takes the samples itself: resolved as it is left) */
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.bd_fbo[0]);
    glBlitFramebuffer(0, 0, rt_w, rt_h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, G.bd_fbo[0]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.bd_fbo[1]);
    glBlitFramebuffer(0, 0, w, h, 0, 0, qw, qh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    cur_fbo = ~0u;
    use_program(G.prog[P_BLUR]);
    set_blend(0);
    set_depth(0);
    set_cull(0);
    use_vao(G.empty_vao);
    use_viewport(qw, qh);
    for (int pass = 0; pass < 2; pass++) {           /* twice both ways: a wide, soft frost */
        use_fbo(G.bd_fbo[2]);
        glUniform2f(G.u_dir, 1.6f / (f32)qw, 0);
        tex_at(U_BLIT, G.bd_tex[1]);
        glBindSampler(U_BLIT, G.smp_lin);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        use_fbo(G.bd_fbo[1]);
        glUniform2f(G.u_dir, 0, 1.6f / (f32)qh);
        tex_at(U_BLIT, G.bd_tex[2]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    tex_at(U_BACKDROP, G.bd_tex[1]);
    tex_at(U_BACKHALF, G.bd_tex[0]);
    frame_target(0, 0);                              /* back to the frame */
    draws_now += 4;
    return 1;
}

/* ---------------------------------------------------------------- 2D */
void gpu_quads(const GpuQuadVertex *v, int n) {
    if (n <= 0 || !egl_ctx) return;
    usize bytes = sizeof *v * (usize)n;
    frame_target(v, n);
    glBindBuffer(GL_ARRAY_BUFFER, G.quad_vb);
    if (quad_at + bytes > quad_cap) {                /* no room behind what this frame has drawn: another, larger */
        if (bytes * 2 > quad_cap) quad_cap = bytes * 2 > (1 << 16) ? bytes * 2 : 1 << 16;
        glBufferData(GL_ARRAY_BUFFER, (gl_word)quad_cap, 0, GL_STREAM_DRAW);
        quad_at = 0;
    }
    /* written behind the frame's earlier quads, which the GPU may not have drawn yet: nothing waits */
    void *to = glMapBufferRange(GL_ARRAY_BUFFER, (gl_word)quad_at, (gl_word)bytes,
                                GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
    if (!to) return;
    mem_copy(to, v, bytes);
    glUnmapBuffer(GL_ARRAY_BUFFER);
    use_program(G.prog[P_2D]);
    if (G.u_glight >= 0) glUniform2f(G.u_glight, gfx_glass_light[0], gfx_glass_light[1]);
    use_vao(G.quad_vao);
    set_blend(1);
    set_depth(0);
    set_cull(0);
    glDrawArrays(GL_TRIANGLES, (i32)(quad_at / sizeof *v), n);
    quad_at += bytes;
    draws_now++;
}

void gpu_clear_depth(void) {
    if (!egl_ctx) return;
    frame_target(0, 0);
    if (depth_clean) return;                         /* nothing has written it since it was cleared */
    set_depth(1);
    glClear(GL_DEPTH_BUFFER_BIT);
    depth_clean = 1;
}

/* ---------------------------------------------------------------- meshes and their textures */
typedef struct { f32 x, y, z; u32 nrm, color; f32 u, v; u32 axes; } MeshVertex;   /* 32 bytes; nrm: 10 bits a part */
typedef struct { u32 vao, vb, ib, count, gen; int idx16, inst_at; } GpuMesh;
typedef struct { u32 tex, gen; } GpuTex;

/* an image as a mesh texture: its own texture with a full mipmap chain, made on first use */
static u32 mesh_texture(Image *img) {
    GpuTex *t = img->gpu_tex;
    if (t && t->gen == ctx_gen) return t->tex;
    if (!t && !(t = img->gpu_tex = plat_alloc(sizeof *t))) return 0;
    t->gen = ctx_gen;
    glGenTextures(1, &t->tex);
    tex_at(U_WORK, t->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img->w, img->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img->px);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (max_aniso > 1) glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, max_aniso);
    return t->tex;
}

void gpu_texture_free(void *tex) {
    GpuTex *t = tex;
    if (!t) return;
    if (t->gen == ctx_gen && egl_ctx) {
        if (cur_tex == t->tex) cur_tex = 0;
        glDeleteTextures(1, &t->tex);
    }
    plat_free(t, sizeof *t);
}

static u32 rgba8(u32 c) { return (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16 | 0xFF000000u; }
static u32 pack10(i64 n) { i64 v = n * 511 / FX; return (u32)(v > 511 ? 511 : v < -511 ? -511 : v) & 1023; }

/* the instances' place in their buffer for the vertex array bound now: seven attributes of GpuInstance */
static void inst_layout(usize at) {
    if (es31) { glBindVertexBuffer(5, G.inst_vb, (gl_word)at, sizeof(GpuInstance)); return; }
    glBindBuffer(GL_ARRAY_BUFFER, G.inst_vb);
    for (u32 i = 0; i < 7; i++) glVertexAttribPointer(5 + i, 4, GL_FLOAT, 0, sizeof(GpuInstance), (void *)(at + i * 16));
}

/* A mesh on the GPU: shared vertices and an index buffer (16-bit when the vertices are few enough). The
 * colour belongs to the triangle in a Mesh, so a vertex is copied only where triangles of different
 * colours meet at it. */
static GpuMesh *upload_mesh(const Mesh *m, GpuMesh *g) {
    usize corners = (usize)m->ntris * 3;
    MeshVertex *v = plat_alloc(sizeof *v * corners);
    u32 *idx = plat_alloc(sizeof(u32) * corners), *first = plat_alloc(sizeof(u32) * ((usize)m->nverts + 1));
    if (!g) g = plat_alloc(sizeof *g);
    u32 nv = 0;
    if (!v || !idx || !first || !g) return g;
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
                d->nrm = pack10(s->nx) | pack10(s->ny) << 10 | pack10(s->nz) << 20;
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
    g->idx16 = nv <= 65536;
    typedef u16 __attribute__((may_alias)) u16a;
    if (g->idx16) for (usize i = 0; i < corners; i++) ((u16a *)idx)[i] = (u16)idx[i];   /* in place: each lands at or before its own */
    u32 b[2];
    glGenBuffers(2, b);
    glGenVertexArrays(1, &g->vao);
    g->vb = b[0]; g->ib = b[1];
    use_vao(g->vao);
    glBindBuffer(GL_ARRAY_BUFFER, g->vb);
    glBufferData(GL_ARRAY_BUFFER, (gl_word)(sizeof *v * nv), v, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ib);    /* (kept by the vertex array) */
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (gl_word)(corners * (g->idx16 ? 2 : 4)), idx, GL_STATIC_DRAW);
    for (u32 i = 0; i < 12; i++) glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof *v, (void *)0);
    glVertexAttribPointer(1, 4, GL_INT_2_10_10_10_REV, 1, sizeof *v, (void *)12);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, 1, sizeof *v, (void *)16);
    glVertexAttribPointer(3, 2, GL_FLOAT, 0, sizeof *v, (void *)20);
    glVertexAttribIPointer(4, 1, GL_UNSIGNED_INT, sizeof *v, (void *)28);
    if (es31) {                                      /* the instances: one binding, moved with one call a draw */
        for (u32 i = 0; i < 7; i++) {
            glVertexAttribFormat(5 + i, 4, GL_FLOAT, 0, i * 16);
            glVertexAttribBinding(5 + i, 5);
        }
        glVertexBindingDivisor(5, 1);
    } else for (u32 i = 0; i < 7; i++) glVertexAttribDivisor(5 + i, 1);
    inst_layout(0);
    g->inst_at = 0;
    g->count = (u32)corners;
    g->gen = ctx_gen;
    plat_free(v, sizeof *v * corners);
    plat_free(idx, sizeof(u32) * corners);
    plat_free(first, sizeof(u32) * ((usize)m->nverts + 1));
    return g;
}

void gpu_mesh_prepare(Mesh *m) {
    if (!m->gpu && m->ntris > 0 && egl_ctx) m->gpu = upload_mesh(m, 0);
}

void gpu_mesh_free(void *gpu) {
    GpuMesh *g = gpu;
    if (!g) return;
    if (g->gen == ctx_gen && egl_ctx && g->vao) {
        u32 b[2] = {g->vb, g->ib};
        if (cur_vao == g->vao) use_vao(0);
        glDeleteVertexArrays(1, &g->vao);
        glDeleteBuffers(2, b);
    }
    plat_free(g, sizeof *g);
}

/* the sun's view: depth only into one half of the shadow map; both cascades are one pass for the GPU */
void gpu_shadow_begin(int c) {
    if (!egl_ctx) return;
    use_fbo(G.shadow_fbo);
    cur_vw = cur_vh = 0;
    glViewport(c * shadow_made, 0, shadow_made, shadow_made);
    set_depth(1);
    set_blend(0);
    set_cull(0);
    if (c == 0) {
        glDepthFunc(GL_LESS);
        glClearDepthf(1.0f);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.5f, 0);
    }
    use_program(G.prog[P_SHADOW]);
    glUniform1f(G.u_casc, (f32)c);
    shadow_casc = c;
}

void gpu_shadow_end(void) {
    if (!egl_ctx) return;
    if (shadow_casc == 1) {                          /* the frame's own way with the depth again */
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthFunc(revz ? GL_GREATER : GL_LESS);
        glClearDepthf(revz ? 0.0f : 1.0f);
    }
    shadow_casc = -1;
}

/* The sea, after the rest of the 3D: drawn as any mesh is, with its own program. (Direct3D takes a copy of
 * the frame and of its depth here, for the sea to mirror: on a phone that is a whole frame stored and
 * fetched again.) */
/* Optional local reflection geometry. Reset every submitted frame. */
static f32 ray_bodies[12][12];
static int ray_count;
void g3d_water_rays_clear(void) { ray_count = 0; }
int g3d_water_ellipsoid(f32 x, f32 y, f32 z, f32 rx, f32 ry, f32 rz, i64 yaw, u32 colour, f32 opacity) {
    if (ray_count == 12 || rx <= 0 || ry <= 0 || rz <= 0) return 0;
    f32 p[12] = { x, y, z, (f32)fsin_fine(yaw) / FX, 1/rx, 1/ry, 1/rz, (f32)fcos_fine(yaw) / FX,
        (colour>>16 & 255)/255.f, (colour>>8 & 255)/255.f, (colour & 255)/255.f, opacity };
    mem_copy(ray_bodies[ray_count++], p, sizeof p);
    return 1;
}
int gpu_water_begin(void) {
    water_pass = 1;
    if (prog3d(pwater)) {
        u32 p = G.prog[pwater];
        use_program(p);
        glUniform1i(glGetUniformLocation(p, "rayCount"), ray_count);
        if (ray_count) glUniform4fv(glGetUniformLocation(p, "rayBodies[0]"), 3*ray_count, &ray_bodies[0][0]);
    }
    return 1;
}
int gpu_water_shade(void) { return 0; }
void gpu_water_end(void) { water_pass = 0; }

/* glass, after all else: blended over what is behind it, the depth tested but not written */
void gpu_glass_begin(void) { glass_pass = 1; }
void gpu_glass_end(void) { glass_pass = 0; }

/* the frame's instances, every pass's, in one upload (a fresh buffer each frame: the GPU may still be
 * reading the last); the draws below pick their part of it */
void gpu_instances(const GpuInstance *inst, int n) {
    inst_ok = n > 0 && egl_ctx;
    if (!inst_ok) return;
    glBindBuffer(GL_ARRAY_BUFFER, G.inst_vb);
    glBufferData(GL_ARRAY_BUFFER, (gl_word)(sizeof *inst * (usize)n), inst, GL_STREAM_DRAW);
}

/* count 0: all of its triangles */
static void mesh_draw(Mesh *m, u32 index0, u32 count, int first, int n) {
    if (!inst_ok || n <= 0 || m->ntris <= 0) return;
    u32 mat = m->material & 255;
    if (shadow_casc >= 0 && (mat == MAT_WATER || mat == MAT_EMISSIVE || mat == MAT_GLASS || mat >= MAT_GLOW_ADD || m->material & MAT_NO_SHADOW)) return;   /* water, lamps, glass, the ground cast none */
    GpuMesh *g = m->gpu;
    if (!g || g->gen != ctx_gen) {                   /* first use (or a new context): its copy, unless this frame's copies are spent */
        if (tough_upload_us > 0 && !tough_shot && upload_spent >= tough_upload_us) { upload_deferred++; return; }
        i64 t = plat_now_us();
        g = m->gpu = upload_mesh(m, g);
        upload_spent += plat_now_us() - t;
    }
    if (!g || !g->vao) return;
    if (shadow_casc < 0) {
        frame_target(0, 0);
        u32 p = G.prog[p3d];
        if (water_pass && mat == MAT_WATER && prog3d(pwater)) p = G.prog[pwater];
        use_program(p);
        set_blend(glass_pass);                       /* opaque things unblended: a tile-based GPU can skip what they hide */
        set_depth(glass_pass ? 2 : 1);
        set_cull(1);
        depth_clean = 0;
        u32 tex = m->texture ? mesh_texture(m->texture) : 0;
        if (tex && tex != cur_tex) { tex_at(U_MESH, tex); cur_tex = tex; }
    }
    use_vao(g->vao);
    if (g->inst_at != first) inst_layout(sizeof(GpuInstance) * (usize)(g->inst_at = first));
    glDrawElementsInstanced(GL_TRIANGLES, (i32)(count ? count : g->count), g->idx16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT,
                            (void *)((usize)index0 * (g->idx16 ? 2 : 4)), n);
    draws_now++;
}

void gpu_mesh_draw(Mesh *m, int first, int n) { mesh_draw(m, 0, 0, first, n); }
void gpu_mesh_draw_part(Mesh *m, u32 index0, u32 count, int inst) { if (count) mesh_draw(m, index0, count, inst, 1); }

/* ---------------------------------------------------------------- pictures */
void gpu_screen_image(const u32 *pixels, int w, int h) {
    if (!egl_ctx) return;
    if (!G.screen_tex) glGenTextures(1, &G.screen_tex);
    tex_at(U_SCREEN, G.screen_tex);
    if (w != screen_w || h != screen_h) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, screen_w = w, screen_h = h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

/* Images live in one big texture, packed in shelves on first use, as in Direct3D: when one finds no room the
 * atlas starts over at the next frame and every image is packed again as it is next drawn (gpu_ok holds the
 * filling it was packed in). Here it begins at 2048 x 2048, 16 MB of a phone's memory, and doubles when it
 * runs out, to 4096 at most. */
static int atlas_make(int size) {
    if (G.atlas_tex) glDeleteTextures(1, &G.atlas_tex);
    glGenTextures(1, &G.atlas_tex);
    tex_at(U_ATLAS_LIN, G.atlas_tex);
    tex_at(U_ATLAS, G.atlas_tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, size, size);
    usize bytes = (usize)size * size * 4;
    void *zero = plat_alloc(bytes);                  /* clear between the images: a stretched one reads a little past its edge */
    if (zero) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, zero);
        plat_free(zero, bytes);
    }
    atlas_size = size;
    return glGetError() == 0;
}

int gpu_image(Image *img, f32 *u0, f32 *v0, f32 *u1, f32 *v1) {
    if (!egl_ctx) return 0;
    if (img->gpu_ok != atlas_gen) {
        int most = max_tex < 4096 ? max_tex : 4096;
        if (img->w > most || img->h > most) return 0;
        if (atlas_size <= 0 && !atlas_make(atlas_size < 0 ? -atlas_size : most < 2048 ? most : 2048)) return 0;
        if (img->w > atlas_size || img->h > atlas_size) { atlas_over = atlas_grow = 1; return 0; }
        if (atlas_x + img->w > atlas_size) { atlas_x = 0; atlas_y += atlas_row + 1; atlas_row = 0; }
        if (atlas_y + img->h > atlas_size) { atlas_over = atlas_grow = 1; return 0; }   /* full */
        img->gpu_x = atlas_x;
        img->gpu_y = atlas_y;
        atlas_x += img->w + 1;
        if (img->h > atlas_row) atlas_row = img->h;
        tex_at(U_ATLAS, G.atlas_tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, img->gpu_x, img->gpu_y, img->w, img->h, GL_RGBA, GL_UNSIGNED_BYTE, img->px);
        img->gpu_ok = atlas_gen;
        gpu_atlas_fill = (atlas_y + atlas_row) * 100 / atlas_size;
    }
    f32 k = 1.0f / (f32)atlas_size;
    *u0 = (f32)img->gpu_x * k;
    *v0 = (f32)img->gpu_y * k;
    *u1 = (f32)(img->gpu_x + img->w) * k;
    *v1 = (f32)(img->gpu_y + img->h) * k;
    return 1;
}

/* ---------------------------------------------------------------- present */
void gpu_present(const u32 *cpu_pixels, int w, int h, int client_w, int client_h) {
    if (!egl_ctx) {                                  /* lost, and not to be had again just then: now and then */
        if (!egl_dpy || ++lost_tries % 60 || !context_again()) return;
    }
    u32 src = G.rt_tex;
    if (cpu_pixels) {                                /* a CPU-rendered frame: uploaded as it is */
        gpu_screen_image(cpu_pixels, w, h);
        src = G.screen_tex;
    } else resolve_frame();
    if (!egl_surf || client_w <= 0 || client_h <= 0) { glFlush(); return; }
    if (vsync_now != (tough_vsync != 0)) eglSwapInterval(egl_dpy, vsync_now = tough_vsync != 0);
    i32 sw = 0, sh = 0;                              /* the surface's own size: a turned phone's follows a frame behind */
    if (!eglQuerySurface(egl_dpy, egl_surf, EGL_WIDTH, &sw) || !eglQuerySurface(egl_dpy, egl_surf, EGL_HEIGHT, &sh) || sw <= 0 || sh <= 0) { sw = client_w; sh = client_h; }
    int vx = view_w > 0 ? view_x : 0, vy = view_w > 0 ? view_y : 0, vw = view_w > 0 ? view_w : sw, vh = view_w > 0 ? view_h : sh;
    use_fbo(0);
    cur_vw = cur_vh = 0;
    if (vx > 0 || vy > 0 || vx + vw < sw || vy + vh < sh) {   /* black round the frame; the whole cleared, so nothing is fetched */
        glViewport(0, 0, sw, sh);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport(vx, sh - vy - vh, vw, vh);
    blit(src, 1, cpu_pixels != 0, tough_render_scale < 100 || vw % w || vh % h);   /* drawn smaller: smooth, else pixel-exact */
    if (!eglSwapBuffers(egl_dpy, egl_surf) && eglGetError() == EGL_CONTEXT_LOST) context_again();
    /* (any other failure: the window is going; the platform says so before the next frame) */
}

int gpu_readback(u32 *dst, int w, int h) {
    if (!egl_ctx || !G.rt_tex || w != rt_w || h != rt_h) return 0;
    resolve_frame();
    use_fbo(ms_on && has_ms_tex ? G.ms_fbo : G.rt_fbo);   /* (a texture that takes the samples itself is resolved as it is read) */
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, dst);
    for (usize i = 0, n = (usize)w * h; i < n; i++) {    /* red first as OpenGL gives it: to ours, blue first */
        u32 c = dst[i];
        dst[i] = (c & 0xFF00FF00u) | (c >> 16 & 255) | (c & 255) << 16;
    }
    return 1;
}

#ifndef __ANDROID__
/* a test's look at what gpu_present put on the "window" (rows from the top, 0xAARRGGBB) */
int gpu_gles_read_window(u32 *dst, int w, int h) {
    if (!egl_surf) return 0;
    use_fbo(0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, dst);
    for (int y = 0; y < h / 2; y++)
        for (int x = 0; x < w; x++) { u32 t = dst[y * w + x]; dst[y * w + x] = dst[(h - 1 - y) * w + x]; dst[(h - 1 - y) * w + x] = t; }
    for (usize i = 0, n = (usize)w * h; i < n; i++) {
        u32 c = dst[i];
        dst[i] = (c & 0xFF00FF00u) | (c >> 16 & 255) | (c & 255) << 16;
    }
    return 1;
}
int gpu_gles_test_lose(void) { return context_again(); }   /* as if the system had taken the context */
#endif
