/*
 * Tough 3D: fixed-point transforms, near-plane clipping, frustum culling, distance fog and a
 * z-buffered triangle rasterizer with Gouraud lighting. All on the CPU: g3d_draw() transforms
 * and sets up triangles on the main thread, then the rasterizer runs inside the 2D command
 * queue, band by band on every core, 8 pixels per step with the compiler's vector types
 * (SSE/AVX2 on x86-64, NEON on ARM64; no intrinsics headers, no libraries).
 */
#include "tough.h"

typedef i32 v8i __attribute__((ext_vector_type(8)));
typedef f32 v8f __attribute__((ext_vector_type(8)));
typedef u32 v8u __attribute__((ext_vector_type(8)));
typedef u32 v8u_un __attribute__((ext_vector_type(8), aligned(4)));
typedef f32 v8f_un __attribute__((ext_vector_type(8), aligned(4)));

#define NEAR_Z 0.05f                 /* units */
#define GUARD 16000                  /* screen coordinates beyond this use the 64-bit path */

static i32 sintab[1024];
static f32 *zbuf;                    /* 1/depth per pixel: bigger = closer, 0 = empty */
static int zbuf_w, zbuf_h;
static i64 light_x, light_y, light_z, ambient = 72;
static i64 cam_x, cam_y, cam_z, cam_sy, cam_cy, cam_sp, cam_cp;
static f32 fog_start = 1e30f, fog_end = 2e30f;
static u32 fog_color;

i64 g3d_focal;
int g3d_tris;
int g3d_objects, g3d_culled;
i64 g3d_vx, g3d_vy, g3d_vz, g3d_px, g3d_py, g3d_pz;

/* one transformed vertex: view space (units), light and fog 0..256 */
typedef struct { f32 x, y, z, l, f; } VVert;
/* one screen-space triangle, ready to rasterize */
typedef struct {
    i32 minx, maxx, miny, maxy, big;
    i32 A[3], B[3];
    i64 C[3];                        /* edge i: A*x + B*y + C >= 0 inside */
    f32 z, zx, zy, l, lx, ly, f, fx, fy;   /* values at (minx, miny) and their x / y steps */
    u32 color;
} RTri;

static VVert *vbuf;
static int vbuf_cap;
static RTri *tris;
static int ntris, tris_cap;

/* ---------------------------------------------------------------- math */

static void build_sintab(void) {     /* Taylor series in Q30 fixed point; no math library */
    const i64 PI_Q30 = 3373259426LL;
    for (int i = 0; i <= 256; i++) {
        i64 x = PI_Q30 * i / 512, term = x, sum = x;
        for (int k = 1; k <= 7; k++) {
            term = ((term * x) >> 30) * x >> 30;
            term = -term / ((2 * k) * (2 * k + 1));
            sum += term;
        }
        i32 v = (i32)((sum + (1 << 13)) >> 14);
        sintab[i] = v;
        sintab[512 - i] = v;
        sintab[(512 + i) & 1023] = -v;
        sintab[(1024 - i) & 1023] = -v;
    }
}

i64 fsin(i64 a) { return sintab[a & 1023]; }
i64 fcos(i64 a) { return sintab[(a + 256) & 1023]; }

/* fine angles: 1024 * 256 per turn, interpolated between table entries */
i64 fsin_fine(i64 a) {
    i64 i = a >> 8, f = a & 255, s0 = sintab[i & 1023], s1 = sintab[(i + 1) & 1023];
    return s0 + ((s1 - s0) * f >> 8);
}
i64 fcos_fine(i64 a) { return fsin_fine(a + (256 << 8)); }

static inline f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

void g3d_light(i64 x, i64 y, i64 z) {
    i64 len = isqrt(x * x + y * y + z * z);
    light_x = x * FX / len;
    light_y = y * FX / len;
    light_z = z * FX / len;
}

void g3d_fog(u32 color, i64 start, i64 end) {
    fog_color = color;
    fog_start = (f32)start / FX;
    fog_end = (f32)end / FX;
    if (fog_end <= fog_start) fog_end = fog_start + 1;
}

void g3d_init(void) {
    if (!sintab[256]) build_sintab();
    g3d_light(-35, 80, -45);
    g3d_focal = gfx_h * 9 / 10;
}

/* ---------------------------------------------------------------- frame */

typedef struct { int unused; } ZClearCmd;
void g3d_exec_zclear(const Band *b, const void *p) {
    (void)p;
    mem_fill32((u32 *)zbuf + b->y0 * b->w, 0, (usize)(b->y1 - b->y0) * b->w);
}

/* marker for meshes recorded for the GPU; the CPU renderer never sees them */
void g3d_exec_gpu_mesh(const Band *b, const void *p) { (void)b; (void)p; }

void g3d_gpu_params(GpuParams *p) {
    p->inv_w = 1.0f / (f32)gfx_w;
    p->inv_h = 1.0f / (f32)gfx_h;
    p->fx = (f32)g3d_focal / (gfx_w * 0.5f);
    p->fy = (f32)g3d_focal / (gfx_h * 0.5f);
    p->near_z = NEAR_Z;
    p->fog_s = fog_start;
    p->fog_e = fog_end;
    p->ambient = (f32)ambient;
    p->fog[0] = (f32)(fog_color >> 16 & 255) / 255;
    p->fog[1] = (f32)(fog_color >> 8 & 255) / 255;
    p->fog[2] = (f32)(fog_color & 255) / 255;
    p->fog[3] = 1;
}

void g3d_begin(void) {
    if (zbuf_w != gfx_w || zbuf_h != gfx_h) {                /* first frame or window resized */
        zbuf = plat_alloc((usize)gfx_w * gfx_h * 4);
        zbuf_w = gfx_w;
        zbuf_h = gfx_h;
    }
    g3d_focal = gfx_h * 9 / 10;                              /* ~58 degree vertical field of view */
    gfx_cmd_push(g3d_exec_zclear, 0, gfx_h - 1, sizeof(ZClearCmd));
    g3d_tris = g3d_objects = g3d_culled = 0;
}

void g3d_frame_reset(void) { ntris = 0; }

/* Orbit camera: looks at (tx, ty, tz) from `dist` away. Negative pitch looks down. */
void g3d_camera(i64 tx, i64 ty, i64 tz, i64 yaw, i64 pitch, i64 dist) {
    cam_sy = fsin(yaw);
    cam_cy = fcos(yaw);
    cam_sp = fsin(pitch);
    cam_cp = fcos(pitch);
    i64 h = fmul(dist, cam_cp);
    cam_x = tx - fmul(h, cam_sy);
    cam_y = ty - fmul(dist, cam_sp);
    cam_z = tz - fmul(h, cam_cy);
}

/* Free camera standing at (x, y, z); yaw and pitch in fine angle units (1024 * 256 per turn). */
void g3d_camera_free(i64 x, i64 y, i64 z, i64 yaw, i64 pitch) {
    cam_sy = fsin_fine(yaw);
    cam_cy = fcos_fine(yaw);
    cam_sp = fsin_fine(pitch);
    cam_cp = fcos_fine(pitch);
    cam_x = x;
    cam_y = y;
    cam_z = z;
}

static void view(i64 x, i64 y, i64 z) {
    i64 dx = x - cam_x, dy = y - cam_y, dz = z - cam_z;
    i64 z1 = (dx * cam_sy + dz * cam_cy) >> 16;
    g3d_vx = (dx * cam_cy - dz * cam_sy) >> 16;
    g3d_vy = (dy * cam_cp - z1 * cam_sp) >> 16;
    g3d_vz = (dy * cam_sp + z1 * cam_cp) >> 16;
}

int g3d_project(i64 x, i64 y, i64 z) {
    view(x, y, z);
    if (g3d_vz < FX / 10) return 0;
    g3d_px = gfx_w / 2 + g3d_vx * g3d_focal / g3d_vz;
    g3d_py = gfx_h / 2 - g3d_vy * g3d_focal / g3d_vz;
    g3d_pz = ((i64)1 << 40) / g3d_vz;
    return 1;
}

/* ---------------------------------------------------------------- triangle setup */

static void setup_tri(const VVert *a, const VVert *b, const VVert *c, u32 color) {
    f32 hw = gfx_w * 0.5f, hh = gfx_h * 0.5f, foc = (f32)g3d_focal;
    f32 fx0 = hw + a->x * foc / a->z, fy0 = hh - a->y * foc / a->z;
    f32 fx1 = hw + b->x * foc / b->z, fy1 = hh - b->y * foc / b->z;
    f32 fx2 = hw + c->x * foc / c->z, fy2 = hh - c->y * foc / c->z;
    const f32 lim = 1e7f;
    if (fx0 < -lim || fx0 > lim || fy0 < -lim || fy0 > lim || fx1 < -lim || fx1 > lim || fy1 < -lim ||
        fy1 > lim || fx2 < -lim || fx2 > lim || fy2 < -lim || fy2 > lim) return;
    i64 x0 = (i64)(fx0 + 0.5f), y0 = (i64)(fy0 + 0.5f), x1 = (i64)(fx1 + 0.5f), y1 = (i64)(fy1 + 0.5f);
    i64 x2 = (i64)(fx2 + 0.5f), y2 = (i64)(fy2 + 0.5f);
    i64 area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (area <= 0) return;                                  /* back face or degenerate */
    i64 minx = max64(min64(min64(x0, x1), x2), 0), maxx = min64(max64(max64(x0, x1), x2), gfx_w - 1);
    i64 miny = max64(min64(min64(y0, y1), y2), 0), maxy = min64(max64(max64(y0, y1), y2), gfx_h - 1);
    if (minx > maxx || miny > maxy) return;
    if (ntris == tris_cap) {
        int ncap = tris_cap ? tris_cap * 2 : 8192;
        RTri *n = plat_alloc(sizeof(RTri) * (usize)ncap);
        if (tris) mem_copy(n, tris, sizeof(RTri) * (usize)ntris);
        tris = n;
        tris_cap = ncap;
    }
    RTri *t = &tris[ntris++];
    t->minx = (i32)minx; t->maxx = (i32)maxx; t->miny = (i32)miny; t->maxy = (i32)maxy;
    i64 lim2 = GUARD;
    t->big = x0 < -lim2 || x0 > lim2 || x1 < -lim2 || x1 > lim2 || x2 < -lim2 || x2 > lim2 ||
             y0 < -lim2 || y0 > lim2 || y1 < -lim2 || y1 > lim2 || y2 < -lim2 || y2 > lim2;
    t->A[0] = (i32)(y1 - y2); t->B[0] = (i32)(x2 - x1); t->C[0] = x1 * y2 - x2 * y1;
    t->A[1] = (i32)(y2 - y0); t->B[1] = (i32)(x0 - x2); t->C[1] = x2 * y0 - x0 * y2;
    t->A[2] = (i32)(y0 - y1); t->B[2] = (i32)(x1 - x0); t->C[2] = x0 * y1 - x1 * y0;
    f32 inv = 1.0f / (f32)area, dx1 = (f32)(x1 - x0), dy1 = (f32)(y1 - y0), dx2 = (f32)(x2 - x0), dy2 = (f32)(y2 - y0);
    f32 ox = (f32)(minx - x0), oy = (f32)(miny - y0);
#define PLANE(v0, v1, v2, out, outx, outy) do {                       \
        f32 d1 = (v1) - (v0), d2 = (v2) - (v0);                       \
        outx = (d1 * dy2 - d2 * dy1) * inv;                           \
        outy = (dx1 * d2 - dx2 * d1) * inv;                           \
        out = (v0) + outx * ox + outy * oy;                           \
    } while (0)
    PLANE(1.0f / a->z, 1.0f / b->z, 1.0f / c->z, t->z, t->zx, t->zy);
    PLANE(a->l, b->l, c->l, t->l, t->lx, t->ly);
    PLANE(a->f, b->f, c->f, t->f, t->fx, t->fy);
#undef PLANE
    t->color = color;
    g3d_tris++;
}

/* clip a triangle against the near plane (z = NEAR_Z) and set up the 1 or 2 results */
static void clip_tri(const VVert *v0, const VVert *v1, const VVert *v2, u32 color) {
    const VVert *in[3] = {v0, v1, v2};
    VVert out[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const VVert *p = in[i], *q = in[(i + 1) % 3];
        int pin = p->z >= NEAR_Z, qin = q->z >= NEAR_Z;
        if (pin) out[n++] = *p;
        if (pin != qin) {
            f32 t = (NEAR_Z - p->z) / (q->z - p->z);
            VVert m = {p->x + (q->x - p->x) * t, p->y + (q->y - p->y) * t, NEAR_Z,
                       p->l + (q->l - p->l) * t, p->f + (q->f - p->f) * t};
            out[n++] = m;
        }
    }
    if (n >= 3) setup_tri(&out[0], &out[1], &out[2], color);
    if (n == 4) setup_tri(&out[0], &out[2], &out[3], color);
}

/* ---------------------------------------------------------------- rasterizer */

typedef struct { RTri *tris; i32 first, last; } TrisCmd;

static inline u32 shade(u32 color, i32 k, i32 f) {
    u32 rb = (color & 0xFF00FF) * (u32)k >> 8 & 0xFF00FF, g = (color & 0xFF00) * (u32)k >> 8 & 0xFF00;
    u32 inv = 256 - (u32)f;
    rb = (rb * inv + (fog_color & 0xFF00FF) * (u32)f) >> 8 & 0xFF00FF;
    g = (g * inv + (fog_color & 0xFF00) * (u32)f) >> 8 & 0xFF00;
    return rb | g;
}

/* 64-bit scalar path for huge triangles (vertices far outside the screen) */
static void raster_big(const Band *b, const RTri *t, int ys, int ye) {
    for (int y = ys; y <= ye; y++) {
        i64 w0 = (i64)t->A[0] * t->minx + (i64)t->B[0] * y + t->C[0];
        i64 w1 = (i64)t->A[1] * t->minx + (i64)t->B[1] * y + t->C[1];
        i64 w2 = (i64)t->A[2] * t->minx + (i64)t->B[2] * y + t->C[2];
        f32 dy = (f32)(y - t->miny), z = t->z + t->zy * dy, l = t->l + t->ly * dy, f = t->f + t->fy * dy;
        u32 *p = b->fb + y * b->w + t->minx;
        f32 *zp = zbuf + y * b->w + t->minx;
        int seen = 0;
        for (int x = t->minx; x <= t->maxx; x++, p++, zp++, w0 += t->A[0], w1 += t->A[1], w2 += t->A[2],
                 z += t->zx, l += t->lx, f += t->fx) {
            if ((w0 | w1 | w2) >= 0) {
                seen = 1;
                if (z > *zp) {
                    *zp = z;
                    *p = shade(t->color, (i32)clampf(l, 0, 256), (i32)clampf(f, 0, 256));
                }
            } else if (seen) break;
        }
    }
}

static void raster(const Band *b, const RTri *t) {
    int ys = t->miny > b->y0 ? t->miny : b->y0, ye = t->maxy < b->y1 - 1 ? t->maxy : b->y1 - 1;
    if (ys > ye) return;
    if (t->big) { raster_big(b, t, ys, ye); return; }
    const v8i lane = {0, 1, 2, 3, 4, 5, 6, 7};
    const v8f lanef = {0, 1, 2, 3, 4, 5, 6, 7};
    const i32 a0 = t->A[0], a1 = t->A[1], a2 = t->A[2];
    const v8i s0 = a0 * 8, s1 = a1 * 8, s2 = a2 * 8;
    const v8f szx = t->zx * 8, slx = t->lx * 8, sfx = t->fx * 8;
    const v8u crb = t->color & 0xFF00FF, cg = t->color & 0xFF00;
    const v8u frb = fog_color & 0xFF00FF, fg = fog_color & 0xFF00;
    const int minx = t->minx, maxx = t->maxx, w = b->w;
    for (int y = ys; y <= ye; y++) {
        i32 r0 = (i32)((i64)a0 * minx + (i64)t->B[0] * y + t->C[0]);
        i32 r1 = (i32)((i64)a1 * minx + (i64)t->B[1] * y + t->C[1]);
        i32 r2 = (i32)((i64)a2 * minx + (i64)t->B[2] * y + t->C[2]);
        f32 dy = (f32)(y - t->miny);
        v8i W0 = r0 + lane * a0, W1 = r1 + lane * a1, W2 = r2 + lane * a2;
        v8f Z = (t->z + t->zy * dy) + lanef * t->zx;
        v8f L = (t->l + t->ly * dy) + lanef * t->lx;
        v8f F = (t->f + t->fy * dy) + lanef * t->fx;
        u32 *p = b->fb + y * w + minx;
        f32 *zp = zbuf + y * w + minx;
        int x = minx, seen = 0, done = 0;
        for (; x + 7 <= maxx; x += 8, p += 8, zp += 8, W0 += s0, W1 += s1, W2 += s2, Z += szx, L += slx, F += sfx) {
            v8i in = (W0 | W1 | W2) >= 0;
            if (!__builtin_reduce_or(in)) {
                if (seen) { done = 1; break; }              /* left the span on this row */
                continue;
            }
            seen = 1;
            v8f zb = *(const v8f_un *)zp;
            v8i m = in & (Z > zb);
            if (!__builtin_reduce_or(m)) continue;
            *(v8f_un *)zp = (v8f)((m & (v8i)Z) | (~m & (v8i)zb));
            v8u k = __builtin_convertvector(__builtin_elementwise_max(__builtin_elementwise_min(L, (v8f)256.0f), (v8f)0.0f), v8u);
            v8u fo = __builtin_convertvector(__builtin_elementwise_max(__builtin_elementwise_min(F, (v8f)256.0f), (v8f)0.0f), v8u);
            v8u rb = (crb * k) >> 8 & 0xFF00FF, g = (cg * k) >> 8 & 0xFF00, inv = 256 - fo;
            rb = (rb * inv + frb * fo) >> 8 & 0xFF00FF;
            g = (g * inv + fg * fo) >> 8 & 0xFF00;
            v8u old = *(const v8u_un *)p;
            *(v8u_un *)p = ((v8u)m & (rb | g)) | (~(v8u)m & old);
        }
        if (done || x > maxx) continue;
        i32 w0 = W0[0], w1 = W1[0], w2 = W2[0];              /* the last few pixels one by one */
        f32 z = Z[0], l = L[0], f = F[0];
        for (; x <= maxx; x++, p++, zp++, w0 += a0, w1 += a1, w2 += a2, z += t->zx, l += t->lx, f += t->fx) {
            if ((w0 | w1 | w2) < 0) continue;
            if (z > *zp) {
                *zp = z;
                *p = shade(t->color, (i32)clampf(l, 0, 256), (i32)clampf(f, 0, 256));
            }
        }
    }
}

static void exec_tris(const Band *b, const void *p) {
    const TrisCmd *c = p;
    for (i32 i = c->first; i < c->last; i++) {
        const RTri *t = &c->tris[i];
        if (t->maxy >= b->y0 && t->miny < b->y1) raster(b, t);
    }
}

/* ---------------------------------------------------------------- drawing meshes */

static void mesh_bounds(Mesh *m) {
    i64 r2 = 0;
    for (int i = 0; i < m->nverts; i++) {
        const Vertex *v = &m->verts[i];
        i64 d = (v->x >> 4) * (v->x >> 4) + (v->y >> 4) * (v->y >> 4) + (v->z >> 4) * (v->z >> 4);
        if (d > r2) r2 = d;
    }
    m->radius = (isqrt(r2) << 4) + 16;
}

/* Draw a mesh: rotate (around X by rx, then around Y by ry), scale per axis, move to (px, py, pz).
 * Returns 0 when the whole mesh is outside the view and was skipped. */
int g3d_draw(const Mesh *cm, i64 px, i64 py, i64 pz, i64 sx, i64 sy, i64 sz, i64 rx, i64 ry) {
    Mesh *m = (Mesh *)cm;
    if (!m->radius) mesh_bounds(m);
    /* frustum culling with the bounding sphere */
    f32 smax = (f32)max64(max64(abs64(sx), abs64(sy)), abs64(sz)) / FX;
    f32 r = (f32)m->radius / FX * smax;
    view(px, py, pz);
    f32 cx = (f32)g3d_vx / FX, cy = (f32)g3d_vy / FX, cz = (f32)g3d_vz / FX;
    f32 tx = gfx_w * 0.5f / (f32)g3d_focal, ty = gfx_h * 0.5f / (f32)g3d_focal;
    f32 kx = 1.0f + tx * 0.5f + tx * tx * 0.25f, ky = 1.0f + ty * 0.5f + ty * ty * 0.25f;   /* >= sqrt(1+t^2) */
    if (cz + r < NEAR_Z || cz - r > fog_end || cx - r * kx > cz * tx || -cx - r * kx > cz * tx ||
        cy - r * ky > cz * ty || -cy - r * ky > cz * ty) {
        g3d_culled++;
        return 0;
    }
    g3d_objects++;
    if (tough_gpu) {
        /* model -> view on the GPU: rows of V * S * Ry * Rx, translation V * (position - camera) */
        f32 cx_ = (f32)fcos(rx) / FX, sx_ = (f32)fsin(rx) / FX, cy_ = (f32)fcos(ry) / FX, sy_ = (f32)fsin(ry) / FX;
        f32 R[3][3] = {{cy_, sy_ * sx_, sy_ * cx_}, {0, cx_, -sx_}, {-sy_, cy_ * sx_, cy_ * cx_}};
        f32 S[3] = {(f32)sx / FX, (f32)sy / FX, (f32)sz / FX};
        f32 vcy = (f32)cam_cy / FX, vsy = (f32)cam_sy / FX, vcp = (f32)cam_cp / FX, vsp = (f32)cam_sp / FX;
        f32 V[3][3] = {{vcy, 0, -vsy}, {-vsp * vsy, vcp, -vsp * vcy}, {vcp * vsy, vsp, vcp * vcy}};
        f32 dx = (f32)(px - cam_x) / FX, dy = (f32)(py - cam_y) / FX, dz = (f32)(pz - cam_z) / FX;
        GpuMeshCmd *c = gfx_cmd_push(g3d_exec_gpu_mesh, 0, gfx_h - 1, sizeof *c);
        c->mesh = m;
        f32 *rows[3] = {c->inst.r0, c->inst.r1, c->inst.r2};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                f32 v = 0;
                for (int k = 0; k < 3; k++) v += V[i][k] * S[k] * R[k][j];
                rows[i][j] = v;
            }
            rows[i][3] = V[i][0] * dx + V[i][1] * dy + V[i][2] * dz;
        }
        f32 L[3] = {(f32)light_x / FX, (f32)light_y / FX, (f32)light_z / FX};
        for (int j = 0; j < 3; j++) c->inst.light[j] = R[0][j] * L[0] + R[1][j] * L[1] + R[2][j] * L[2];
        c->inst.light[3] = 0;
        g3d_tris += m->ntris;
        return 1;
    }
    if (m->nverts > vbuf_cap) {
        vbuf_cap = m->nverts * 2;
        vbuf = plat_alloc(sizeof(VVert) * (usize)vbuf_cap);
    }
    i64 cxr = fcos(rx), snx = fsin(rx), cyr = fcos(ry), sny = fsin(ry), diffuse = 256 - ambient;
    f32 fog_scale = 256.0f / (fog_end - fog_start);
    int all_in = 1;
    for (int k = 0; k < m->nverts; k++) {
        const Vertex *v = &m->verts[k];
        i64 y1 = (v->y * cxr - v->z * snx) >> 16, z1 = (v->y * snx + v->z * cxr) >> 16;
        i64 x2 = (v->x * cyr + z1 * sny) >> 16, z2 = (z1 * cyr - v->x * sny) >> 16;
        i64 ny = (v->ny * cxr - v->nz * snx) >> 16, nz1 = (v->ny * snx + v->nz * cxr) >> 16;
        i64 nx = (v->nx * cyr + nz1 * sny) >> 16, nz = (nz1 * cyr - v->nx * sny) >> 16;
        i64 d = (nx * light_x + ny * light_y + nz * light_z) >> 16;
        view(px + fmul(x2, sx), py + fmul(y1, sy), pz + fmul(z2, sz));
        VVert *o = &vbuf[k];
        o->x = (f32)g3d_vx / FX;
        o->y = (f32)g3d_vy / FX;
        o->z = (f32)g3d_vz / FX;
        o->l = (f32)(ambient + (max64(d, 0) * diffuse >> 16));
        o->f = clampf((o->z - fog_start) * fog_scale, 0, 256);
        if (o->z < NEAR_Z) all_in = 0;
    }
    int first = ntris;
    for (int t = 0; t < m->ntris; t++) {
        const Tri *tr = &m->tris[t];
        const VVert *a = &vbuf[tr->a], *b = &vbuf[tr->b], *c = &vbuf[tr->c];
        if (all_in || (a->z >= NEAR_Z && b->z >= NEAR_Z && c->z >= NEAR_Z)) setup_tri(a, b, c, tr->color);
        else if (a->z >= NEAR_Z || b->z >= NEAR_Z || c->z >= NEAR_Z) clip_tri(a, b, c, tr->color);
    }
    if (ntris == first) return 1;
    i32 ymin = tris[first].miny, ymax = tris[first].maxy;
    for (int i = first + 1; i < ntris; i++) {
        if (tris[i].miny < ymin) ymin = tris[i].miny;
        if (tris[i].maxy > ymax) ymax = tris[i].maxy;
    }
    TrisCmd *cmd = gfx_cmd_push(exec_tris, ymin, ymax, sizeof *cmd);
    cmd->tris = tris;                /* if the array grows later, the old copy stays valid until reset */
    cmd->first = first;
    cmd->last = ntris;
    return 1;
}

/* ---------------------------------------------------------------- meshes */

Mesh *mesh_new(int maxv, int maxt) {
    Mesh *m = plat_alloc(sizeof *m);
    m->verts = plat_alloc(sizeof(Vertex) * (usize)maxv);
    m->tris = plat_alloc(sizeof(Tri) * (usize)maxt);
    return m;
}

int mesh_vertex(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz) {
    Vertex *v = &m->verts[m->nverts];
    v->x = x; v->y = y; v->z = z;
    v->nx = nx; v->ny = ny; v->nz = nz;
    m->radius = 0;
    return m->nverts++;
}

void mesh_tri(Mesh *m, int a, int b, int c, u32 color) {
    Tri *t = &m->tris[m->ntris++];
    t->a = a; t->b = b; t->c = c;
    t->color = color;
}

Mesh *mesh_sphere(int stacks, int slices, u32 c1, u32 c2) {
    if (!sintab[256]) build_sintab();
    Mesh *m = mesh_new((stacks + 1) * (slices + 1), stacks * slices * 2);
    for (int i = 0; i <= stacks; i++) {
        i64 phi = i * 512 / stacks, y = fcos(phi), r = fsin(phi);
        for (int j = 0; j <= slices; j++) {
            i64 th = j * 1024 / slices, x = fmul(r, fcos(th)), z = fmul(r, fsin(th));
            mesh_vertex(m, x, y, z, x, y, z);
        }
    }
    for (int i = 0; i < stacks; i++)
        for (int j = 0; j < slices; j++) {
            int a = i * (slices + 1) + j, b = a + slices + 1;
            u32 c = (j / 2) & 1 ? c2 : c1;
            mesh_tri(m, a, a + 1, b, c);
            mesh_tri(m, a + 1, b + 1, b, c);
        }
    return m;
}

Mesh *mesh_floor(int n, i64 size, u32 c1, u32 c2) {
    Mesh *m = mesh_new((n + 1) * (n + 1), n * n * 2);
    i64 half = n * size / 2;
    for (int i = 0; i <= n; i++)
        for (int j = 0; j <= n; j++) mesh_vertex(m, j * size - half, 0, i * size - half, 0, FX, 0);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            int a = i * (n + 1) + j, b = a + n + 1;
            u32 c = (i + j) & 1 ? c2 : c1;
            mesh_tri(m, a, b, a + 1, c);
            mesh_tri(m, a + 1, b, b + 1, c);
        }
    return m;
}

/* Box from (-0.5, 0, -0.5) to (0.5, 1, 0.5): sits on the ground, flat-shaded sides, own roof color. */
Mesh *mesh_box(u32 side, u32 roof) {
    static const i8 faces[6][4][3] = {
        {{-1, 0, -1}, {-1, 2, -1}, {1, 2, -1}, {1, 0, -1}},   /* -z */
        {{1, 0, 1}, {1, 2, 1}, {-1, 2, 1}, {-1, 0, 1}},       /* +z */
        {{-1, 0, 1}, {-1, 2, 1}, {-1, 2, -1}, {-1, 0, -1}},   /* -x */
        {{1, 0, -1}, {1, 2, -1}, {1, 2, 1}, {1, 0, 1}},       /* +x */
        {{-1, 2, -1}, {-1, 2, 1}, {1, 2, 1}, {1, 2, -1}},     /* top */
        {{-1, 0, 1}, {-1, 0, -1}, {1, 0, -1}, {1, 0, 1}},     /* bottom */
    };
    static const i8 normals[6][3] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    Mesh *m = mesh_new(24, 12);
    for (int f = 0; f < 6; f++) {
        int base = m->nverts;
        for (int k = 0; k < 4; k++)
            mesh_vertex(m, faces[f][k][0] * FX / 2, faces[f][k][1] * FX / 2, faces[f][k][2] * FX / 2,
                        normals[f][0] * FX, normals[f][1] * FX, normals[f][2] * FX);
        u32 c = f == 4 ? roof : side;
        mesh_tri(m, base, base + 1, base + 2, c);
        mesh_tri(m, base, base + 2, base + 3, c);
    }
    return m;
}
