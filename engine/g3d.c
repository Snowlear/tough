/*
 * Tough 3D: fixed-point transforms, near-plane clipping, frustum culling, distance fog, textures and a
 * z-buffered triangle rasterizer with Gouraud lighting.
 *
 * g3d_draw_pose() culls a mesh with its bounding sphere and then either records it for the GPU
 * (one instance: model->view matrix, light, tint, texture scale) or transforms and sets up its
 * triangles for the CPU rasterizer, which runs inside the command queue, band by band on every
 * core: 8 pixels per step with the compiler's vector types for flat triangles, perspective-correct
 * texture mapping for textured ones. No math library, no intrinsics headers.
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
const f32 *g3d_cpu_depth(void) {
    return !tough_gpu && zbuf_w == gfx_w && zbuf_h == gfx_h ? zbuf : 0;
}
static i64 light_x, light_y, light_z, ambient = 72, sun_k = FX;
static i64 cam_x, cam_y, cam_z, cam_sy, cam_cy, cam_sp, cam_cp;
static f32 fog_start = 1e30f, fog_end = 2e30f, fog_scale;   /* fog_scale = 256 / (end - start) */
static u32 fog_color;

i64 g3d_focal;
int g3d_tris;
int g3d_objects, g3d_culled;
i64 g3d_vx, g3d_vy, g3d_vz, g3d_px, g3d_py, g3d_pz;

/* one transformed vertex: view space (units), light 0..256, texture coordinates */
typedef struct { f32 x, y, z, l, u, v; } VVert;
/* One screen-space triangle, ready to rasterize. Everything is interpolated with perspective: the
 * planes hold value/depth (linear on screen) and each pixel multiplies by its depth; fog comes from
 * that depth too, so a triangle of any size is lit and fogged the same as on the GPU. */
typedef struct {
    i32 minx, maxx, miny, maxy, big;
    i32 A[3], B[3];
    i64 C[3];                        /* edge i: A*x + B*y + C >= 0 inside */
    f32 z, zx, zy;                   /* 1/depth at (minx, miny) and its x / y steps */
    f32 l, lx, ly;                   /* light/depth */
    f32 uz, uzx, uzy, vz, vzx, vzy;  /* u/depth and v/depth */
    const Image *tex;
    u32 color, tile;                 /* tile of an atlas texture */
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
    if (!sintab[256]) build_sintab();
    i64 i = a >> 8, f = a & 255, s0 = sintab[i & 1023], s1 = sintab[(i + 1) & 1023];
    return s0 + ((s1 - s0) * f >> 8);
}
i64 fcos_fine(i64 a) { return fsin_fine(a + (256 << 8)); }

/* angle of (x, y) in fine units, like atan2(y, x): polynomial on one octant, no math library */
i64 fatan2_fine(i64 y, i64 x) {
    f32 ax = (f32)(x < 0 ? -x : x), ay = (f32)(y < 0 ? -y : y);
    if (ax == 0 && ay == 0) return 0;
    f32 a = ax < ay ? ax / ay : ay / ax, s = a * a;
    f32 r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;   /* atan(a), radians */
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    if (y < 0) r = -r;
    return (i64)(r * (1024.0f * 256.0f / 6.28318548f));
}

f32 tough_sqrtf(f32 x) {
    if (x <= 0) return 0;
    union { f32 f; u32 i; } u = {x};
    u.i = 0x1FBD1DF5 + (u.i >> 1);                           /* first guess from the exponent */
    f32 r = u.f;
    for (int k = 0; k < 3; k++) r = 0.5f * (r + x / r);     /* Newton */
    return r;
}

static inline f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline f32 floorf_(f32 v) { f32 t = (f32)(i32)v; return t > v ? t - 1 : t; }

void g3d_light(i64 x, i64 y, i64 z) {
    i64 len = isqrt(x * x + y * y + z * z);
    light_x = x * FX / len;
    light_y = y * FX / len;
    light_z = z * FX / len;
}

void g3d_ambient(int a) { ambient = clamp64(a, 0, 256); }
void g3d_sun(i64 strength) { sun_k = clamp64(strength, 0, FX); }
static u32 sky_sun = 0xFFFFFF, sky_zen = 0, sky_hor = 0;
void g3d_sky(u32 sun_color, u32 zenith, u32 horizon) { sky_sun = sun_color; sky_zen = zenith; sky_hor = horizon; }
static u32 amb_up = 0x808080, amb_dn = 0x808080;
static f32 wet_k;
void g3d_ambient_sky(u32 up, u32 down) { amb_up = up; amb_dn = down; }
void g3d_wet(f32 wet) { wet_k = wet < 0 ? 0 : wet > 1 ? 1 : wet; }
Image *g3d_detail_img;
static f32 detail_m;
void g3d_detail(Image *grain, f32 metres) { g3d_detail_img = metres > 0 ? grain : 0; detail_m = grain ? metres : 0; }
static f32 grade_k[3] = {0, 1, 0}, haze_k[2];
void g3d_grade(f32 contrast, f32 saturation, f32 warmth) { grade_k[0] = contrast; grade_k[1] = saturation; grade_k[2] = warmth; }
void g3d_haze(f32 per_km, f32 most) { haze_k[0] = per_km > 0 ? per_km / 1000 : 0; haze_k[1] = most; }
static int sheen_on;
void g3d_sheen(int on) { sheen_on = on != 0; }
static int env_studio;
void g3d_env(int studio) { env_studio = studio; }
static int shadows_on;
f32 tough_shadow_far = 420;
int tough_prefetch_us = 2000;
static i64 prefetch_spent;                                   /* this frame's, of tough_prefetch_us */
static int prefetch_full;                                    /* the last frame's ran out */
int g3d_prefetch_full(void) { return prefetch_full; }
static f32 sh_r[2][3], sh_u[2][3], sh_w[2][3], sh_half[2];   /* the cascades, in the world */
void g3d_shadows(int on) { shadows_on = on; }

/* a mesh draw's bounding sphere against a cascade's square, seen from the sun */
int g3d_shadow_wants(const GpuMeshCmd *c, int k) {
    u32 mat = c->mesh->material;
    if (mat & MAT_NO_SHADOW || (mat & 255) == MAT_WATER || (mat & 255) == MAT_EMISSIVE || (mat & 255) == MAT_GLASS || (mat & 255) >= MAT_GLOW_ADD) return 0;   /* casts none: the sun comes through glass */
    const GpuInstance *in = &c->inst;
    f32 s = 0;
    for (int j = 0; j < 3; j++) {                                   /* the largest scale: a column's length */
        f32 l = in->r0[j] * in->r0[j] + in->r1[j] * in->r1[j] + in->r2[j] * in->r2[j];
        if (l > s) s = l;
    }
    f32 rad = (f32)c->mesh->radius / FX * tough_sqrtf(s);
    if (c->mesh->radius <= 0) return 1;
    f32 d[3] = {in->world[0] - sh_w[k][0], in->world[1] - sh_w[k][1], in->world[2] - sh_w[k][2]};
    f32 a = d[0] * sh_r[k][0] + d[1] * sh_r[k][1] + d[2] * sh_r[k][2], b = d[0] * sh_u[k][0] + d[1] * sh_u[k][1] + d[2] * sh_u[k][2];
    return a < sh_half[k] + rad && a > -sh_half[k] - rad && b < sh_half[k] + rad && b > -sh_half[k] - rad;
}

static f32 fog_banks[G3D_FOG_BANKS][4], fog_bank_ramp = 1;

void g3d_fog_bank(int i, f32 x0, f32 z0, f32 x1, f32 z1, f32 ramp) {
    if (i < 0 || i >= G3D_FOG_BANKS) return;
    if (x1 <= x0) { x0 = z0 = 0; x1 = z1 = -1; }                    /* off: nothing is inside */
    fog_banks[i][0] = x0; fog_banks[i][1] = z0; fog_banks[i][2] = x1; fog_banks[i][3] = z1;
    fog_bank_ramp = ramp > 1 ? ramp : 1;
}

static u32 fog_top;
static f32 fog_hy;
void g3d_fog_sky(u32 top, f32 horizon_y) { fog_top = top; fog_hy = horizon_y > 0 ? horizon_y : 0; }

void g3d_fog(u32 color, i64 start, i64 end) {
    fog_color = color;
    fog_start = (f32)start / FX;
    fog_end = (f32)end / FX;
    if (fog_end <= fog_start) fog_end = fog_start + 1;
    fog_scale = 256.0f / (fog_end - fog_start);
}

/* the focal length in pixels for the frame's height: from the field of view, or the classic h * 0.9 */
static int fov_deg;
void g3d_set_fov(int degrees) { fov_deg = degrees <= 0 ? 0 : (int)clamp64(degrees, 20, 120); }
static i64 focal_for(int h) {
    if (!fov_deg) return h * 9 / 10;
    i64 half = (i64)fov_deg * (1024 * 256) / 720;                 /* half the angle, fine units */
    return (i64)h / 2 * fcos_fine(half) / max64(fsin_fine(half), 1);
}

void g3d_init(void) {
    if (!sintab[256]) build_sintab();
    g3d_light(-35, 80, -45);
    g3d_focal = focal_for(gfx_h);
}

/* ---------------------------------------------------------------- frame */

typedef struct { int unused; } ZClearCmd;
void g3d_exec_zclear(const Band *b, const void *p) {
    (void)p;
    mem_fill32((u32 *)zbuf + b->y0 * b->w, 0, (usize)(b->y1 - b->y0) * b->w);
}

/* marker for meshes recorded for the GPU; the CPU renderer never sees them */
void g3d_exec_gpu_mesh(const Band *b, const void *p) { (void)b; (void)p; }

/* the frame's own lights, as given; g3d_gpu_params picks the nearest */
#define LIGHT_CANDIDATES 512
typedef struct { f32 x, y, z, dx, dy, dz, range, cin, cout, r, g, b; } DynLight;
static DynLight dyn_lights[LIGHT_CANDIDATES];
int g3d_lights_max = G3D_LIGHTS;
static int ndyn, npicked;
static f32 picked[G3D_LIGHTS][4];                    /* the lights in use: world x, y, z, reach */

static void light_set(DynLight *l, f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 range, f32 cos_in, f32 cos_out, u32 color, f32 strength) {
    f32 dl = tough_sqrtf(dx * dx + dy * dy + dz * dz);
    l->x = x; l->y = y; l->z = z; l->range = range;
    if (dl < 1e-4f || cos_out <= -1) { l->dx = l->dy = l->dz = 0; l->cout = -2; l->cin = -1; }
    else { l->dx = dx / dl; l->dy = dy / dl; l->dz = dz / dl; l->cout = cos_out; l->cin = cos_in > cos_out + 1e-3f ? cos_in : cos_out + 1e-3f; }
    l->r = (f32)(color >> 16 & 255) / 255 * strength;
    l->g = (f32)(color >> 8 & 255) / 255 * strength;
    l->b = (f32)(color & 255) / 255 * strength;
}

void g3d_add_light(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 range, f32 cos_in, f32 cos_out, u32 color, f32 strength) {
    if (ndyn >= LIGHT_CANDIDATES || range <= 0 || strength <= 0) return;
    light_set(&dyn_lights[ndyn++], x, y, z, dx, dy, dz, range, cos_in, cos_out, color, strength);
}

/* ---------------------------------------------------------------- lights a game keeps, and the grid */
static inline f32 lg_abs(f32 v) { return v < 0 ? -v : v; }
static inline f32 lg_min(f32 a, f32 b) { return a < b ? a : b; }
static inline f32 lg_max(f32 a, f32 b) { return a > b ? a : b; }
static DynLight *st_lights;
static f32 *st_k;                                            /* each one's own scale */
static int nst, st_cap, st_dirty;
static f32 st_scale = 1, st_maxr;
#define ST_BUCKET 256.0f                                     /* the kept lights by square of the ground */
static i32 *st_start, *st_items;
static int st_nx, st_nz, st_cells;
static f32 st_x0, st_z0;
int tough_light_grid = 2, g3d_grid_lights;
int tough_hdr = 1, tough_bloom = 1;
static f32 exposure_k = 1, emissive_k = 1;
void g3d_exposure(f32 exposure, f32 emissive) { exposure_k = exposure > 0 ? exposure : 1; emissive_k = emissive > 0 ? emissive : 1; }

int g3d_static_light(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 range, f32 cos_in, f32 cos_out, u32 color, f32 strength) {
    if (range <= 0 || strength <= 0) return -1;
    if (nst == st_cap) {
        int cap = st_cap ? st_cap * 2 : 1024;
        DynLight *n = plat_alloc(sizeof *n * (usize)cap);
        if (!n) return -1;
        f32 *k = plat_alloc(sizeof(f32) * (usize)cap);
        if (!k) return -1;
        if (st_lights) {
            mem_copy(n, st_lights, sizeof *n * (usize)nst); plat_free(st_lights, sizeof *n * (usize)st_cap);
            mem_copy(k, st_k, sizeof(f32) * (usize)nst); plat_free(st_k, sizeof(f32) * (usize)st_cap);
        }
        st_lights = n;
        st_k = k;
        st_cap = cap;
    }
    light_set(&st_lights[nst], x, y, z, dx, dy, dz, range, cos_in, cos_out, color, strength);
    if (range > st_maxr) st_maxr = range;
    st_k[nst] = 1;
    st_dirty = 1;
    return nst++;
}

void g3d_static_lights_clear(void) { nst = 0; st_maxr = 0; st_dirty = 1; }
void g3d_static_lights_scale(f32 k) { st_scale = k > 0 ? k : 0; }
void g3d_static_light_scale(int id, f32 k) { if (id >= 0 && id < nst) st_k[id] = k > 0 ? k : 0; }

static void st_index(void) {                                 /* the kept lights by bucket, once they changed */
    if (st_start) { plat_free(st_start, sizeof(i32) * (usize)(st_cells + 1)); plat_free(st_items, sizeof(i32) * (usize)st_cap); }
    st_start = st_items = 0;
    st_cells = 0;
    if (!nst) return;
    f32 x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    for (int i = 0; i < nst; i++) {
        x0 = lg_min(x0, st_lights[i].x); x1 = lg_max(x1, st_lights[i].x);
        z0 = lg_min(z0, st_lights[i].z); z1 = lg_max(z1, st_lights[i].z);
    }
    st_x0 = x0; st_z0 = z0;
    st_nx = (int)((x1 - x0) / ST_BUCKET) + 1; st_nz = (int)((z1 - z0) / ST_BUCKET) + 1;
    st_cells = st_nx * st_nz;
    st_start = plat_alloc(sizeof(i32) * (usize)(st_cells + 1));
    st_items = plat_alloc(sizeof(i32) * (usize)st_cap);
    mem_set(st_start, 0, sizeof(i32) * (usize)(st_cells + 1));
    for (int i = 0; i < nst; i++) {
        int b = (int)((st_lights[i].z - z0) / ST_BUCKET) * st_nx + (int)((st_lights[i].x - x0) / ST_BUCKET);
        st_start[b + 1]++;
    }
    for (int b = 0; b < st_cells; b++) st_start[b + 1] += st_start[b];
    static i32 *fill;
    static int fill_n;
    if (fill_n < st_cells) { if (fill) plat_free(fill, sizeof(i32) * (usize)fill_n); fill_n = st_cells; fill = plat_alloc(sizeof(i32) * (usize)fill_n); }
    mem_copy(fill, st_start, sizeof(i32) * (usize)st_cells);
    for (int i = 0; i < nst; i++) {
        int b = (int)((st_lights[i].z - z0) / ST_BUCKET) * st_nx + (int)((st_lights[i].x - x0) / ST_BUCKET);
        st_items[fill[b]++] = i;
    }
}

/* this frame's lights that can reach what is within `reach` of the eye: dynamic ones as -1 - i, kept ones as i */
#define GRID_SIDE 64
#define GRID_LIGHTS 4096
#define GRID_CELL_MAX 48
#define GRID_IDX (1 << 17)
#define CAND_MAX (GRID_LIGHTS * 2)
static i32 cand[CAND_MAX];
static f32 cand_d[CAND_MAX];
static int ncand;
static const DynLight *cand_light(int c, f32 *k) { *k = c < 0 ? 1 : st_scale * st_k[c]; return c < 0 ? &dyn_lights[-1 - c] : &st_lights[c]; }
static void cand_add(int c, f32 cx, f32 cy, f32 cz, f32 reach, const f32 V2[3]) {
    if (ncand >= CAND_MAX) return;
    f32 k;
    const DynLight *l = cand_light(c, &k);
    if (k <= 0) return;                                          /* off */
    f32 rx = l->x - cx, ry = l->y - cy, rz = l->z - cz;
    if (lg_abs(rx) > reach + l->range || lg_abs(rz) > reach + l->range) return;
    if (V2[0] * rx + V2[1] * ry + V2[2] * rz + l->range < 0) return;          /* all behind the eye */
    f32 d = tough_sqrtf(rx * rx + ry * ry + rz * rz);
    if (d - l->range > fog_end) return;
    cand[ncand] = c;
    cand_d[ncand++] = d - l->range * 0.5f;
}
static void cand_gather(f32 cx, f32 cy, f32 cz, f32 reach, const f32 V2[3]) {
    ncand = 0;
    for (int i = 0; i < ndyn; i++) cand_add(-1 - i, cx, cy, cz, reach, V2);
    if (st_dirty) { st_index(); st_dirty = 0; }
    if (!nst || st_scale <= 0) return;
    f32 m = reach + st_maxr;
    int bx0 = (int)clampf((cx - m - st_x0) / ST_BUCKET, 0, (f32)(st_nx - 1)), bx1 = (int)clampf((cx + m - st_x0) / ST_BUCKET, 0, (f32)(st_nx - 1));
    int bz0 = (int)clampf((cz - m - st_z0) / ST_BUCKET, 0, (f32)(st_nz - 1)), bz1 = (int)clampf((cz + m - st_z0) / ST_BUCKET, 0, (f32)(st_nz - 1));
    if (cx + m < st_x0 || cz + m < st_z0 || cx - m > st_x0 + st_nx * ST_BUCKET || cz - m > st_z0 + st_nz * ST_BUCKET) return;
    for (int bz = bz0; bz <= bz1; bz++)
        for (int bx = bx0; bx <= bx1; bx++) {
            int b = bz * st_nx + bx;
            for (int j = st_start[b]; j < st_start[b + 1]; j++) cand_add(st_items[j], cx, cy, cz, reach, V2);
        }
}
static void cand_sort(void) {                                /* nearest first (a gap sort: a few thousand at most) */
    for (int gap = ncand / 2; gap > 0; gap /= 2)
        for (int i = gap; i < ncand; i++) {
            i32 c = cand[i];
            f32 d = cand_d[i];
            int j = i;
            while (j >= gap && cand_d[j - gap] > d) { cand[j] = cand[j - gap]; cand_d[j] = cand_d[j - gap]; j -= gap; }
            cand[j] = c;
            cand_d[j] = d;
        }
}

static f32 grid_lights[GRID_LIGHTS * 12];
static u32 grid_cells[GRID_SIDE * GRID_SIDE * 2], grid_idx[GRID_IDX], grid_cnt[GRID_SIDE * GRID_SIDE];
static void cell_span(f32 o, f32 r, f32 R, f32 cell, int *a, int *b) {
    *a = (int)clampf(floorf_((o - r + R) / cell), 0, GRID_SIDE - 1);
    *b = (int)clampf(floorf_((o + r + R) / cell), 0, GRID_SIDE - 1);
    if (o + r + R < 0 || o - r - R > 0) *b = *a - 1;            /* all outside */
}
/* the grid: the lights near the eye into view space, and per cell of the ground round it the ones that reach it */
static void build_grid(GpuParams *p, f32 cx, f32 cy, f32 cz, f32 V[3][3]) {
    for (int k = 0; k < 4; k++) p->lg[k] = 0;
    g3d_grid_lights = 0;
    int q = tough_light_grid;
    if (q <= 0 || !tough_gpu || !gpu_light_grid(0)) return;
    f32 R = q == 1 ? 150.0f : q == 2 ? 300.0f : 600.0f, cell = 2 * R / GRID_SIDE;
    cand_gather(cx, cy, cz, R, V[2]);
    if (!ncand) return;
    cand_sort();
    int n = ncand < GRID_LIGHTS ? ncand : GRID_LIGHTS;
    mem_set(grid_cnt, 0, sizeof grid_cnt);
    for (int i = 0; i < n; i++) {
        f32 k;
        const DynLight *l = cand_light(cand[i], &k);
        f32 r[3] = {l->x - cx, l->y - cy, l->z - cz}, d[3] = {l->dx, l->dy, l->dz}, *o = grid_lights + i * 12;
        for (int a = 0; a < 3; a++) {
            o[a] = V[a][0] * r[0] + V[a][1] * r[1] + V[a][2] * r[2];
            o[4 + a] = V[a][0] * d[0] + V[a][1] * d[1] + V[a][2] * d[2];
        }
        o[3] = l->range; o[7] = l->cout;
        o[8] = l->r * k; o[9] = l->g * k; o[10] = l->b * k; o[11] = l->cin;
        int x0, x1, z0, z1;
        cell_span(r[0], l->range, R, cell, &x0, &x1);
        cell_span(r[2], l->range, R, cell, &z0, &z1);
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++)
                if (grid_cnt[z * GRID_SIDE + x] < GRID_CELL_MAX) grid_cnt[z * GRID_SIDE + x]++;
    }
    u32 at = 0;
    for (int c = 0; c < GRID_SIDE * GRID_SIDE; c++) {           /* where each cell's list starts, all within GRID_IDX */
        if (at + grid_cnt[c] > GRID_IDX) grid_cnt[c] = GRID_IDX - at;
        grid_cells[c * 2] = at;
        grid_cells[c * 2 + 1] = 0;
        at += grid_cnt[c];
    }
    for (int i = 0; i < n; i++) {                              /* nearest first, so a full cell keeps those */
        const f32 *o = grid_lights + i * 12;
        f32 ox = V[0][0] * o[0] + V[1][0] * o[1] + V[2][0] * o[2], oz = V[0][2] * o[0] + V[1][2] * o[1] + V[2][2] * o[2];
        int x0, x1, z0, z1;
        cell_span(ox, o[3], R, cell, &x0, &x1);
        cell_span(oz, o[3], R, cell, &z0, &z1);
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                u32 *c = grid_cells + (z * GRID_SIDE + x) * 2;
                if (c[1] < grid_cnt[z * GRID_SIDE + x]) grid_idx[c[0] + c[1]++] = (u32)i;
            }
    }
    GpuLightGrid G = {grid_lights, n, grid_cells, GRID_SIDE * GRID_SIDE, grid_idx, (int)at};
    if (!gpu_light_grid(&G)) return;
    p->lg[0] = R; p->lg[1] = 1 / cell; p->lg[2] = GRID_SIDE; p->lg[3] = (f32)n;
    g3d_grid_lights = n;
}

/* the nearest lights that can reach what is in view, into view space; with the grid on, it draws them all */
static void pick_lights(GpuParams *p) {
    f32 cx = (f32)cam_x / FX, cy = (f32)cam_y / FX, cz = (f32)cam_z / FX;
    f32 vcy = (f32)cam_cy / FX, vsy = (f32)cam_sy / FX, vcp = (f32)cam_cp / FX, vsp = (f32)cam_sp / FX;
    f32 V[3][3] = {{vcy, 0, -vsy}, {-vsp * vsy, vcp, -vsp * vcy}, {vcp * vsy, vsp, vcp * vcy}};
    build_grid(p, cx, cy, cz, V);
    if (p->lg[3] > 0) { npicked = 0; p->nl[0] = p->nl[1] = p->nl[2] = p->nl[3] = 0; return; }
    if (nst && st_scale > 0) {                               /* no grid: the nearest kept ones join the frame's own */
        cand_gather(cx, cy, cz, 200, V[2]);
        cand_sort();
        for (int i = 0; i < ncand && ndyn < LIGHT_CANDIDATES && i < G3D_LIGHTS * 2; i++)
            if (cand[i] >= 0) {
                DynLight l = st_lights[cand[i]];
                f32 k = st_scale * st_k[cand[i]];
                l.r *= k; l.g *= k; l.b *= k;
                dyn_lights[ndyn++] = l;
            }
    }
    static f32 score[LIGHT_CANDIDATES];
    p->nl[1] = 0;
    for (int i = 0; i < ndyn; i++) {
        const DynLight *l = &dyn_lights[i];
        f32 rx = l->x - cx, ry = l->y - cy, rz = l->z - cz, vz = V[2][0] * rx + V[2][1] * ry + V[2][2] * rz;
        f32 d = tough_sqrtf(rx * rx + ry * ry + rz * rz);
        score[i] = vz + l->range < 0 || d - l->range > fog_end ? 1e30f : d - l->range * 0.5f;   /* all behind: no use */
    }
    int n = 0, most = (int)clamp64(g3d_lights_max, 0, G3D_LIGHTS);
    while (n < most) {
        int best = -1;
        for (int i = 0; i < ndyn; i++)
            if (score[i] < 1e29f && (best < 0 || score[i] < score[best])) best = i;
        if (best < 0) break;
        score[best] = 1e30f;
        const DynLight *l = &dyn_lights[best];
        f32 r[3] = {l->x - cx, l->y - cy, l->z - cz}, d[3] = {l->dx, l->dy, l->dz};
        for (int k = 0; k < 3; k++) {
            p->lp[n][k] = V[k][0] * r[0] + V[k][1] * r[1] + V[k][2] * r[2];
            p->ld[n][k] = V[k][0] * d[0] + V[k][1] * d[1] + V[k][2] * d[2];
        }
        p->lp[n][3] = l->range;
        p->ld[n][3] = l->cout;
        p->lc[n][0] = l->r; p->lc[n][1] = l->g; p->lc[n][2] = l->b; p->lc[n][3] = l->cin;
        picked[n][0] = l->x; picked[n][1] = l->y; picked[n][2] = l->z; picked[n][3] = l->range;
        f32 reach = tough_sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]) + l->range;
        if (reach > p->nl[1]) p->nl[1] = reach;
        n++;
    }
    npicked = n;
    p->nl[0] = (f32)n;
    p->nl[2] = p->nl[3] = 0;
}

/* the lights whose reach touches a mesh draw's bounding sphere, as bits (nearest light: bit 0) */
void g3d_light_mask(GpuMeshCmd *c) {
    GpuInstance *in = &c->inst;
    u32 mask = 0;
    if (npicked && c->mesh->radius > 0) {
        f32 s = 0;
        for (int j = 0; j < 3; j++) {
            f32 l = in->r0[j] * in->r0[j] + in->r1[j] * in->r1[j] + in->r2[j] * in->r2[j];
            if (l > s) s = l;
        }
        f32 rad = (f32)c->mesh->radius / FX * tough_sqrtf(s);
        for (int i = 0; i < npicked; i++) {
            f32 dx = in->world[0] - picked[i][0], dy = in->world[1] - picked[i][1], dz = in->world[2] - picked[i][2], q = rad + picked[i][3];
            if (dx * dx + dy * dy + dz * dz < q * q) mask |= 1u << i;
        }
        if (rad > 40) mask &= 0xFu;                      /* the ground, roads, blocks: the four nearest lights (cost) */
    } else if (npicked) mask = 0xFu;
    in->tint[3] = (f32)mask;
}

/* the frame's camera for the GPU's culling: its place, its rotation (world -> view), the frustum's slopes */
static f32 fc_cam[3], fc_V[3][3], fc_tx, fc_ty, fc_kx, fc_ky;

f32 g3d_inst_scale(const GpuInstance *in) {
    f32 s = 0;
    for (int j = 0; j < 3; j++) {                                   /* the largest scale: a column's length */
        f32 l = in->r0[j] * in->r0[j] + in->r1[j] * in->r1[j] + in->r2[j] * in->r2[j];
        if (l > s) s = l;
    }
    return tough_sqrtf(s);
}

int g3d_sphere_passes(const GpuInstance *in, const f32 *c, f32 r, int want) {
    f32 v[3] = {in->r0[0] * c[0] + in->r0[1] * c[1] + in->r0[2] * c[2] + in->r0[3],
                in->r1[0] * c[0] + in->r1[1] * c[1] + in->r1[2] * c[2] + in->r1[3],
                in->r2[0] * c[0] + in->r2[1] * c[1] + in->r2[2] * c[2] + in->r2[3]};
    int out = 0;
    if (want & 1 && !(v[2] + r < NEAR_Z || v[2] - r > fog_end || v[0] - r * fc_kx > v[2] * fc_tx || -v[0] - r * fc_kx > v[2] * fc_tx ||
                      v[1] - r * fc_ky > v[2] * fc_ty || -v[1] - r * fc_ky > v[2] * fc_ty)) out |= 1;
    if (want & 6) {
        f32 w[3];                                                   /* back to the world, from the camera */
        for (int j = 0; j < 3; j++) w[j] = fc_V[0][j] * v[0] + fc_V[1][j] * v[1] + fc_V[2][j] * v[2] + fc_cam[j];
        for (int k = 0; k < 2; k++) {
            if (!(want & 2 << k)) continue;
            f32 d[3] = {w[0] - sh_w[k][0], w[1] - sh_w[k][1], w[2] - sh_w[k][2]};
            f32 a = d[0] * sh_r[k][0] + d[1] * sh_r[k][1] + d[2] * sh_r[k][2], b = d[0] * sh_u[k][0] + d[1] * sh_u[k][1] + d[2] * sh_u[k][2];
            if (a < sh_half[k] + r && a > -sh_half[k] - r && b < sh_half[k] + r && b > -sh_half[k] - r) out |= 2 << k;
        }
    }
    return out;
}

void g3d_gpu_params(GpuParams *p) {
    p->cloud_eye[0] = (f32)cam_x * (0.001f / FX);
    p->cloud_eye[1] = (f32)cam_y * (0.001f / FX);
    p->cloud_eye[2] = (f32)cam_z * (0.001f / FX);
    p->cloud_eye[3] = 0;
    mem_set(p->cloud_wind, 0, sizeof p->cloud_wind);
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
    u32 cs[3] = {sky_sun, sky_zen ? sky_zen : 0x4A78AE, sky_hor ? sky_hor : fog_color};
    f32 *ds[3] = {p->sunc, p->skyz, p->skyh};
    for (int k = 0; k < 3; k++) {
        ds[k][0] = (f32)(cs[k] >> 16 & 255) / 255; ds[k][1] = (f32)(cs[k] >> 8 & 255) / 255; ds[k][2] = (f32)(cs[k] & 255) / 255; ds[k][3] = 1;
    }
    p->skyz[3] = env_studio ? 1.0f : 0;                  /* what shining things mirror: the street, or a studio */
    for (int i = 0; i < G3D_FOG_BANKS; i++)
        for (int k = 0; k < 4; k++) p->fbank[i][k] = fog_banks[i][k];
    p->fbramp[0] = fog_bank_ramp;
    p->fogt[0] = (f32)(fog_top >> 16 & 255) / 255;
    p->fogt[1] = (f32)(fog_top >> 8 & 255) / 255;
    p->fogt[2] = (f32)(fog_top & 255) / 255;
    p->fogt[3] = fog_hy;
    p->hdr[0] = exposure_k; p->hdr[1] = emissive_k; p->hdr[2] = tough_bloom ? 0.6f : 0; p->hdr[3] = tough_hdr > 0 ? 1.0f : 0;
    for (int k = 0; k < 3; k++) {                         /* 0x80: 1, as g3d_ambient gives it */
        p->amb_up[k] = (f32)(amb_up >> (16 - 8 * k) & 255) / 128;
        p->amb_dn[k] = (f32)(amb_dn >> (16 - 8 * k) & 255) / 128;
    }
    p->amb_up[3] = wet_k; p->amb_dn[3] = g3d_detail_img ? detail_m : 0;
    for (int k = 0; k < 3; k++) p->grade[k] = grade_k[k];
    p->grade[3] = grade_k[0] != 0 || grade_k[1] != 1 || grade_k[2] != 0 ? 1.0f : 0;
    p->haze[0] = haze_k[0]; p->haze[1] = haze_k[1]; p->haze[2] = sheen_on ? 1.0f : 0; p->haze[3] = 0;
    p->time = ((f32)tough_ticks + (f32)tough_alpha / FX) / 60.0f;       /* seconds, smooth between steps */
    p->sun = (f32)sun_k / FX;
    /* the camera's rotation back to the world: the columns of the view rotation */
    f32 vcy = (f32)cam_cy / FX, vsy = (f32)cam_sy / FX, vcp = (f32)cam_cp / FX, vsp = (f32)cam_sp / FX;
    f32 c0[3] = {vcy, -vsp * vsy, vcp * vsy}, c1[3] = {0, vcp, vsp}, c2[3] = {-vsy, -vsp * vcy, vcp * vcy};
    for (int i = 0; i < 3; i++) { p->vi0[i] = c0[i]; p->vi1[i] = c1[i]; p->vi2[i] = c2[i]; }
    f32 V[3][3] = {{vcy, 0, -vsy}, {-vsp * vsy, vcp, -vsp * vcy}, {vcp * vsy, vsp, vcp * vcy}};
    mem_copy(fc_V, V, sizeof V);
    fc_cam[0] = (f32)cam_x / FX; fc_cam[1] = (f32)cam_y / FX; fc_cam[2] = (f32)cam_z / FX;
    fc_tx = gfx_w * 0.5f / (f32)g3d_focal; fc_ty = gfx_h * 0.5f / (f32)g3d_focal;
    fc_kx = 1.0f + fc_tx * 0.5f + fc_tx * fc_tx * 0.25f; fc_ky = 1.0f + fc_ty * 0.5f + fc_ty * fc_ty * 0.25f;
    f32 L[3] = {(f32)light_x / FX, (f32)light_y / FX, (f32)light_z / FX};
    for (int i = 0; i < 3; i++) p->lightw[i] = L[i];
    p->shadows = shadows_on && L[1] > 0.02f && sun_k > FX / 4 ? 1.0f : 0.0f;
    p->stexel = 1.0f / (f32)tough_shadow_size;
    /* two cascades: near the camera and sharp, wider and coarser; each centred a little ahead of the
     * camera and snapped to its texels, so the shadows stay still while the camera moves */
    f32 fw[3] = {c0[2], 0, c2[2]}, fl = tough_sqrtf(fw[0] * fw[0] + fw[2] * fw[2]);
    if (fl > 1e-3f) { fw[0] /= fl; fw[2] /= fl; }
    f32 f[3] = {-L[0], -L[1], -L[2]}, r[3] = {f[2], 0, -f[0]}, rl = tough_sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-3f) { r[0] = 1; r[2] = 0; rl = 1; }
    r[0] /= rl; r[2] /= rl;
    f32 u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    f32 cam[3] = {(f32)cam_x / FX, (f32)cam_y / FX, (f32)cam_z / FX};
    f32 alt = cam[1] > 0 ? cam[1] : 0;
    f32 half[2] = {60, tough_shadow_far + alt * 1.2f}, range[2] = {700, 2500};
    if (half[1] > 2000 * tough_shadow_far / 420) half[1] = 2000 * tough_shadow_far / 420;
    for (int c = 0; c < 2; c++) {
        f32 ctr[3] = {cam[0] + fw[0] * half[c] * 0.7f, cam[1], cam[2] + fw[2] * half[c] * 0.7f};
        f32 texel = 2 * half[c] / (f32)tough_shadow_size;
        f32 pr = ctr[0] * r[0] + ctr[1] * r[1] + ctr[2] * r[2], pu = ctr[0] * u[0] + ctr[1] * u[1] + ctr[2] * u[2];
        f32 dr = (f32)(i64)(pr / texel) * texel - pr, du = (f32)(i64)(pu / texel) * texel - pu;
        for (int i = 0; i < 3; i++) {
            p->sr[c][i] = r[i] / half[c];
            p->su[c][i] = u[i] / half[c];
            p->sf[c][i] = f[i] / range[c];
            p->sc[c][i] = ctr[i] + r[i] * dr + u[i] * du - cam[i];
            sh_r[c][i] = r[i];
            sh_u[c][i] = u[i];
            sh_w[c][i] = p->sc[c][i] + cam[i];
        }
        sh_half[c] = half[c];
    }
    pick_lights(p);
}

void g3d_begin(void) {
    if (zbuf_w != gfx_w || zbuf_h != gfx_h) {                /* first frame or window resized */
        if (zbuf) plat_free(zbuf, (usize)zbuf_w * zbuf_h * 4);
        zbuf = plat_alloc((usize)gfx_w * gfx_h * 4);
        zbuf_w = gfx_w;
        zbuf_h = gfx_h;
    }
    g3d_focal = focal_for(gfx_h);                            /* ~58 degree vertical field of view, unless set */
    prefetch_full = prefetch_spent >= tough_prefetch_us;
    prefetch_spent = 0;
    gfx_cmd_push(g3d_exec_zclear, 0, gfx_h - 1, sizeof(ZClearCmd));
    g3d_tris = g3d_objects = g3d_culled = 0;
}

void g3d_frame_reset(void) { ntris = 0; ndyn = 0; }

/* ---------------------------------------------------------------- cameras */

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

/* Camera at the eye, looking at the target. */
void g3d_camera_lookat(i64 ex, i64 ey, i64 ez, i64 tx, i64 ty, i64 tz) {
    f32 dx = (f32)(tx - ex), dy = (f32)(ty - ey), dz = (f32)(tz - ez);
    f32 h = tough_sqrtf(dx * dx + dz * dz), len = tough_sqrtf(dx * dx + dy * dy + dz * dz);
    if (len <= 0) return;
    if (h <= 0) h = 1e-6f;
    cam_sy = (i64)(dx / h * FX);
    cam_cy = (i64)(dz / h * FX);
    cam_sp = (i64)(dy / len * FX);
    cam_cp = (i64)(h / len * FX);
    cam_x = ex;
    cam_y = ey;
    cam_z = ez;
}

/* camera heading and pitch in fine angle units (for sky panoramas, compasses) */
i64 g3d_camera_yaw(void) { return fatan2_fine(cam_sy, cam_cy); }
i64 g3d_camera_pitch(void) { return fatan2_fine(cam_sp, cam_cp); }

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

/* ---------------------------------------------------------------- poses */

static void mat_mul(i64 *out, const i64 *a, const i64 *b) {   /* 3x3, FX */
    i64 r[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r[i * 3 + j] = (a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j]) >> 16;
    mem_copy(out, r, sizeof r);
}

/* yaw turns +z towards +x, pitch lifts +z towards +y, roll dips +x towards -y (bank right); fine angles */
void pose_set(Pose *p, i64 x, i64 y, i64 z, i64 sx, i64 sy, i64 sz, i64 yaw, i64 pitch, i64 roll) {
    i64 cy = fcos_fine(yaw), sny = fsin_fine(yaw), cp = fcos_fine(pitch), snp = fsin_fine(pitch);
    i64 cr = fcos_fine(roll), snr = fsin_fine(roll);
    i64 ry[9] = {cy, 0, sny, 0, FX, 0, -sny, 0, cy};
    i64 rx[9] = {FX, 0, 0, 0, cp, snp, 0, -snp, cp};
    i64 rz[9] = {cr, snr, 0, -snr, cr, 0, 0, 0, FX};
    mat_mul(p->n, ry, rx);
    mat_mul(p->n, p->n, rz);
    for (int i = 0; i < 3; i++)                              /* m = R * diag(s): scale in model space */
        for (int j = 0; j < 3; j++) p->m[i * 3 + j] = fmul(p->n[i * 3 + j], j == 0 ? sx : j == 1 ? sy : sz);
    p->x = x; p->y = y; p->z = z;
    p->uvs[0] = sx; p->uvs[1] = sy; p->uvs[2] = sz;
    p->tint = 0xFFFFFF;
    p->matp = 0;
}

/* ---------------------------------------------------------------- triangle setup */

/* Plane of value/depth over the screen, from view space only. Screen coordinates of clipped corners
 * can be enormous, and slopes taken from them lose all precision; the edge vectors of the triangle do
 * not. With n the triangle normal and d = n.V0, 1/depth = n.r / d for the screen ray r = (x', y', 1),
 * and value/depth = k.r with k = (A0 - g.V0) / d * n + g, g being the value's gradient in the plane. */
typedef struct { f32 e1[3], e2[3], n[3], v0[3], nn, d; } TriFrame;

static void plane_of(const TriFrame *t, f32 a0, f32 a1, f32 a2, f32 *k) {
    f32 d1 = a1 - a0, d2 = a2 - a0, g[3];
    const f32 *e1 = t->e1, *e2 = t->e2, *n = t->n;
    f32 p[3] = {e2[1] * n[2] - e2[2] * n[1], e2[2] * n[0] - e2[0] * n[2], e2[0] * n[1] - e2[1] * n[0]};   /* e2 x n */
    f32 q[3] = {n[1] * e1[2] - n[2] * e1[1], n[2] * e1[0] - n[0] * e1[2], n[0] * e1[1] - n[1] * e1[0]};   /* n x e1 */
    for (int i = 0; i < 3; i++) g[i] = (d1 * p[i] + d2 * q[i]) / t->nn;
    f32 s = (a0 - (g[0] * t->v0[0] + g[1] * t->v0[1] + g[2] * t->v0[2])) / t->d;
    for (int i = 0; i < 3; i++) k[i] = s * n[i] + g[i];
}

/* value/depth at pixel (x0, y0) and its steps per pixel in x and y */
static void plane_to_screen(const f32 *k, f32 x0, f32 y0, f32 *v, f32 *vx, f32 *vy) {
    f32 hw = gfx_w * 0.5f, hh = gfx_h * 0.5f, foc = (f32)g3d_focal;
    *vx = k[0] / foc;
    *vy = -k[1] / foc;
    *v = k[0] * (x0 - hw) / foc + k[1] * (hh - y0) / foc + k[2];
}

static void setup_tri(const VVert *a, const VVert *b, const VVert *c, u32 color, const Image *tex, u32 tile) {
    f32 hw = gfx_w * 0.5f, hh = gfx_h * 0.5f, foc = (f32)g3d_focal;
    f32 fx0 = hw + a->x * foc / a->z, fy0 = hh - a->y * foc / a->z;
    f32 fx1 = hw + b->x * foc / b->z, fy1 = hh - b->y * foc / b->z;
    f32 fx2 = hw + c->x * foc / c->z, fy2 = hh - c->y * foc / c->z;
    const f32 lim = 1e9f;                                    /* keeps the 64-bit edge functions exact */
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
    TriFrame fr = {{b->x - a->x, b->y - a->y, b->z - a->z}, {c->x - a->x, c->y - a->y, c->z - a->z}, {0, 0, 0},
                   {a->x, a->y, a->z}, 0, 0};
    fr.n[0] = fr.e1[1] * fr.e2[2] - fr.e1[2] * fr.e2[1];
    fr.n[1] = fr.e1[2] * fr.e2[0] - fr.e1[0] * fr.e2[2];
    fr.n[2] = fr.e1[0] * fr.e2[1] - fr.e1[1] * fr.e2[0];
    fr.nn = fr.n[0] * fr.n[0] + fr.n[1] * fr.n[1] + fr.n[2] * fr.n[2];
    fr.d = fr.n[0] * a->x + fr.n[1] * a->y + fr.n[2] * a->z;
    if (fr.nn <= 0 || fr.d == 0) { ntris--; return; }       /* seen exactly edge-on */
    f32 k[3], sx = (f32)minx, sy = (f32)miny;
    for (int i = 0; i < 3; i++) k[i] = fr.n[i] / fr.d;      /* 1/depth */
    plane_to_screen(k, sx, sy, &t->z, &t->zx, &t->zy);
    plane_of(&fr, a->l, b->l, c->l, k);
    plane_to_screen(k, sx, sy, &t->l, &t->lx, &t->ly);
    t->tex = tex;
    if (tex) {
        plane_of(&fr, a->u, b->u, c->u, k);
        plane_to_screen(k, sx, sy, &t->uz, &t->uzx, &t->uzy);
        plane_of(&fr, a->v, b->v, c->v, k);
        plane_to_screen(k, sx, sy, &t->vz, &t->vzx, &t->vzy);
    }
    t->color = color;
    t->tile = tile;
    g3d_tris++;
}

/* clip a triangle against the near plane (z = NEAR_Z) and set up the 1 or 2 results */
static void clip_tri(const VVert *v0, const VVert *v1, const VVert *v2, u32 color, const Image *tex, u32 tile) {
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
                       p->l + (q->l - p->l) * t, p->u + (q->u - p->u) * t, p->v + (q->v - p->v) * t};
            out[n++] = m;
        }
    }
    if (n >= 3) setup_tri(&out[0], &out[1], &out[2], color, tex, tile);
    if (n == 4) setup_tri(&out[0], &out[2], &out[3], color, tex, tile);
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

static inline u32 modulate(u32 a, u32 b) {                  /* per channel a * b / 255 */
    u32 r = ((a >> 16 & 255) * (b >> 16 & 255) + 255) >> 8;
    u32 g = ((a >> 8 & 255) * (b >> 8 & 255) + 255) >> 8;
    u32 bl = ((a & 255) * (b & 255) + 255) >> 8;
    return r << 16 | g << 8 | bl;
}

/* nearest, repeating; in an atlas each tile repeats on its own */
static inline u32 texel(const Image *t, f32 u, f32 v, u32 tile) {
    i32 nx = t->tiles_x > 1 ? t->tiles_x : 1, ny = t->tiles_y > 1 ? t->tiles_y : 1;
    i32 tw = t->w / nx, th = t->h / ny;
    i32 x = (i32)((u - floorf_(u)) * (f32)tw), y = (i32)((v - floorf_(v)) * (f32)th);
    if (x >= tw) x = tw - 1;
    if (y >= th) y = th - 1;
    x += (i32)(tile % (u32)nx) * tw;
    y += (i32)(tile / (u32)nx % (u32)ny) * th;
    return t->px[y * t->w + x];
}

/* light and fog of one pixel from the interpolated light/depth and the pixel's depth */
static inline i32 light_at(f32 lz, f32 depth) { return (i32)clampf(lz * depth, 0, 256); }
static inline i32 fog_at(f32 depth) { return (i32)clampf((depth - fog_start) * fog_scale, 0, 256); }

/* textured triangles: one pixel at a time, u and v divided by depth per pixel (perspective correct) */
static void raster_tex(const Band *b, const RTri *t, int ys, int ye) {
    for (int y = ys; y <= ye; y++) {
        i64 w0 = (i64)t->A[0] * t->minx + (i64)t->B[0] * y + t->C[0];
        i64 w1 = (i64)t->A[1] * t->minx + (i64)t->B[1] * y + t->C[1];
        i64 w2 = (i64)t->A[2] * t->minx + (i64)t->B[2] * y + t->C[2];
        f32 dy = (f32)(y - t->miny);
        f32 z = t->z + t->zy * dy, l = t->l + t->ly * dy;
        f32 uz = t->uz + t->uzy * dy, vz = t->vz + t->vzy * dy;
        u32 *p = b->fb + y * b->w + t->minx;
        f32 *zp = zbuf + y * b->w + t->minx;
        int seen = 0;
        for (int x = t->minx; x <= t->maxx; x++, p++, zp++, w0 += t->A[0], w1 += t->A[1], w2 += t->A[2],
                 z += t->zx, l += t->lx, uz += t->uzx, vz += t->vzx) {
            if ((w0 | w1 | w2) >= 0) {
                seen = 1;
                if (z > *zp) {
                    *zp = z;
                    f32 iz = 1.0f / z;
                    u32 c = modulate(texel(t->tex, uz * iz, vz * iz, t->tile), t->color);
                    *p = shade(c, light_at(l, iz), fog_at(iz));
                }
            } else if (seen) break;
        }
    }
}

/* 64-bit scalar path for huge triangles (vertices far outside the screen) */
static void raster_big(const Band *b, const RTri *t, int ys, int ye) {
    for (int y = ys; y <= ye; y++) {
        i64 w0 = (i64)t->A[0] * t->minx + (i64)t->B[0] * y + t->C[0];
        i64 w1 = (i64)t->A[1] * t->minx + (i64)t->B[1] * y + t->C[1];
        i64 w2 = (i64)t->A[2] * t->minx + (i64)t->B[2] * y + t->C[2];
        f32 dy = (f32)(y - t->miny), z = t->z + t->zy * dy, l = t->l + t->ly * dy;
        u32 *p = b->fb + y * b->w + t->minx;
        f32 *zp = zbuf + y * b->w + t->minx;
        int seen = 0;
        for (int x = t->minx; x <= t->maxx; x++, p++, zp++, w0 += t->A[0], w1 += t->A[1], w2 += t->A[2],
                 z += t->zx, l += t->lx) {
            if ((w0 | w1 | w2) >= 0) {
                seen = 1;
                if (z > *zp) {
                    *zp = z;
                    f32 iz = 1.0f / z;
                    *p = shade(t->color, light_at(l, iz), fog_at(iz));
                }
            } else if (seen) break;
        }
    }
}

static void raster(const Band *b, const RTri *t) {
    int ys = t->miny > b->y0 ? t->miny : b->y0, ye = t->maxy < b->y1 - 1 ? t->maxy : b->y1 - 1;
    if (ys > ye) return;
    if (t->tex) { raster_tex(b, t, ys, ye); return; }
    if (t->big) { raster_big(b, t, ys, ye); return; }
    const v8i lane = {0, 1, 2, 3, 4, 5, 6, 7};
    const v8f lanef = {0, 1, 2, 3, 4, 5, 6, 7};
    const i32 a0 = t->A[0], a1 = t->A[1], a2 = t->A[2];
    const v8i s0 = a0 * 8, s1 = a1 * 8, s2 = a2 * 8;
    const v8f szx = t->zx * 8, slx = t->lx * 8;
    const v8u crb = t->color & 0xFF00FF, cg = t->color & 0xFF00;
    const v8u frb = fog_color & 0xFF00FF, fg = fog_color & 0xFF00;
    const v8f fs = fog_start, fsc = fog_scale;
    const int minx = t->minx, maxx = t->maxx, w = b->w;
    for (int y = ys; y <= ye; y++) {
        i32 r0 = (i32)((i64)a0 * minx + (i64)t->B[0] * y + t->C[0]);
        i32 r1 = (i32)((i64)a1 * minx + (i64)t->B[1] * y + t->C[1]);
        i32 r2 = (i32)((i64)a2 * minx + (i64)t->B[2] * y + t->C[2]);
        f32 dy = (f32)(y - t->miny);
        v8i W0 = r0 + lane * a0, W1 = r1 + lane * a1, W2 = r2 + lane * a2;
        v8f Z = (t->z + t->zy * dy) + lanef * t->zx;
        v8f L = (t->l + t->ly * dy) + lanef * t->lx;
        u32 *p = b->fb + y * w + minx;
        f32 *zp = zbuf + y * w + minx;
        int x = minx, seen = 0, done = 0;
        for (; x + 7 <= maxx; x += 8, p += 8, zp += 8, W0 += s0, W1 += s1, W2 += s2, Z += szx, L += slx) {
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
            v8f D = 1.0f / Z;                                /* depth of the 8 pixels */
            v8u k = __builtin_convertvector(__builtin_elementwise_max(__builtin_elementwise_min(L * D, (v8f)256.0f), (v8f)0.0f), v8u);
            v8u fo = __builtin_convertvector(__builtin_elementwise_max(__builtin_elementwise_min((D - fs) * fsc, (v8f)256.0f), (v8f)0.0f), v8u);
            v8u rb = (crb * k) >> 8 & 0xFF00FF, g = (cg * k) >> 8 & 0xFF00, inv = 256 - fo;
            rb = (rb * inv + frb * fo) >> 8 & 0xFF00FF;
            g = (g * inv + fg * fo) >> 8 & 0xFF00;
            v8u old = *(const v8u_un *)p;
            *(v8u_un *)p = ((v8u)m & (rb | g)) | (~(v8u)m & old);
        }
        if (done || x > maxx) continue;
        i32 w0 = W0[0], w1 = W1[0], w2 = W2[0];              /* the last few pixels one by one */
        f32 z = Z[0], l = L[0];
        for (; x <= maxx; x++, p++, zp++, w0 += a0, w1 += a1, w2 += a2, z += t->zx, l += t->lx) {
            if ((w0 | w1 | w2) < 0) continue;
            if (z > *zp) {
                *zp = z;
                f32 iz = 1.0f / z;
                *p = shade(t->color, light_at(l, iz), fog_at(iz));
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

/* ---------------------------------------------------------------- big meshes in parts */

static char whole_mesh;                                      /* parts == &whole_mesh: small, drawn whole */

const MeshParts *g3d_mesh_parts(const Mesh *m) { return m->parts && m->parts != &whole_mesh ? m->parts : 0; }

static void parts_free(Mesh *m) {
    MeshParts *p = (MeshParts *)g3d_mesh_parts(m);
    if (p) {
        plat_free(p->order, sizeof(u32) * (usize)p->ntris);
        plat_free(p, sizeof *p + sizeof(MeshPart) * (usize)p->n);
    }
    m->parts = 0;
}

/* Cells of a grid over the mesh (seen from above), each taking the triangles whose middle lies in it;
 * `order` lists the triangles cell by cell, so a part is a run of it. Only before the GPU copy is made,
 * which is made in that order. */
static void mesh_split(Mesh *m) {
    parts_free(m);
    m->parts = &whole_mesh;
    f32 rad = (f32)m->radius / FX;
    if (m->gpu || m->ntris < 2048 || rad < 48) return;
    f32 x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
    for (int i = 0; i < m->nverts; i++) {
        f32 x = (f32)m->verts[i].x / FX, z = (f32)m->verts[i].z / FX;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (z < z0) z0 = z;
        if (z > z1) z1 = z;
    }
    f32 cell = clampf(rad / 8, 16, 96);
    int nx = (int)((x1 - x0) / cell) + 1, nz = (int)((z1 - z0) / cell) + 1;
    if (nx > 32) nx = 32;
    if (nz > 32) nz = 32;
    if (nx * nz < 2) return;
    f32 sx = nx / (x1 - x0 + 1e-3f), sz = nz / (z1 - z0 + 1e-3f);
    u32 *cell_of = plat_alloc(sizeof(u32) * (usize)m->ntris), *start = plat_alloc(sizeof(u32) * (usize)(nx * nz + 1));
    for (int t = 0; t < m->ntris; t++) {
        const Tri *tr = &m->tris[t];
        const Vertex *a = &m->verts[tr->a], *b = &m->verts[tr->b], *c = &m->verts[tr->c];
        f32 x = (f32)(a->x + b->x + c->x) / (3.0f * FX), z = (f32)(a->z + b->z + c->z) / (3.0f * FX);
        int ix = (int)((x - x0) * sx), iz = (int)((z - z0) * sz);
        ix = ix < 0 ? 0 : ix >= nx ? nx - 1 : ix;
        iz = iz < 0 ? 0 : iz >= nz ? nz - 1 : iz;
        cell_of[t] = (u32)(iz * nx + ix);
        start[cell_of[t] + 1]++;
    }
    int used = 0;
    for (int k = 0; k < nx * nz; k++) { used += start[k + 1] > 0; start[k + 1] += start[k]; }
    MeshParts *P = plat_alloc(sizeof *P + sizeof(MeshPart) * (usize)used);
    P->n = 0;
    P->ntris = m->ntris;
    P->order = plat_alloc(sizeof(u32) * (usize)m->ntris);
    for (int k = 0; k < nx * nz; k++)
        if (start[k + 1] > start[k]) {
            MeshPart *q = &P->part[P->n++];
            q->first = start[k];
            q->count = start[k + 1] - start[k];
        }
    for (int t = 0; t < m->ntris; t++) P->order[start[cell_of[t]]++] = (u32)t;
    for (int k = 0; k < P->n; k++) {                         /* each part's sphere: its box's middle, out to its farthest corner */
        MeshPart *q = &P->part[k];
        f32 lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (u32 t = q->first; t < q->first + q->count; t++) {
            const Tri *tr = &m->tris[P->order[t]];
            const i32 ix[3] = {tr->a, tr->b, tr->c};
            for (int j = 0; j < 3; j++) {
                const Vertex *v = &m->verts[ix[j]];
                f32 p[3] = {(f32)v->x / FX, (f32)v->y / FX, (f32)v->z / FX};
                for (int d = 0; d < 3; d++) { if (p[d] < lo[d]) lo[d] = p[d]; if (p[d] > hi[d]) hi[d] = p[d]; }
            }
        }
        f32 r2 = 0;
        for (int d = 0; d < 3; d++) q->c[d] = (lo[d] + hi[d]) * 0.5f;
        for (u32 t = q->first; t < q->first + q->count; t++) {
            const Tri *tr = &m->tris[P->order[t]];
            const i32 ix[3] = {tr->a, tr->b, tr->c};
            for (int j = 0; j < 3; j++) {
                const Vertex *v = &m->verts[ix[j]];
                f32 dx = (f32)v->x / FX - q->c[0], dy = (f32)v->y / FX - q->c[1], dz = (f32)v->z / FX - q->c[2], d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > r2) r2 = d2;
            }
        }
        q->r = tough_sqrtf(r2) + 0.01f;
    }
    plat_free(cell_of, sizeof(u32) * (usize)m->ntris);
    plat_free(start, sizeof(u32) * (usize)(nx * nz + 1));
    m->parts = P;
}

void g3d_mesh_ready(Mesh *m) {
    if (!m || m->nverts == 0) return;
    if (!m->radius) { mesh_bounds(m); if (m->parts) parts_free(m); }
    if (tough_gpu && !m->parts) mesh_split(m);            /* before its GPU copy, made in the parts' order */
}

static inline i64 uv_scale(const Pose *p, u32 axis) { return axis < 3 ? p->uvs[axis] : FX; }

/* is a sphere (centre, radius in FX) at least partly inside the view and closer than the fog's end? */
int g3d_visible(i64 x, i64 y, i64 z, i64 radius) {
    view(x, y, z);
    f32 r = (f32)radius / FX, cx = (f32)g3d_vx / FX, cy = (f32)g3d_vy / FX, cz = (f32)g3d_vz / FX;
    f32 tx = gfx_w * 0.5f / (f32)g3d_focal, ty = gfx_h * 0.5f / (f32)g3d_focal;
    f32 kx = 1.0f + tx * 0.5f + tx * tx * 0.25f, ky = 1.0f + ty * 0.5f + ty * ty * 0.25f;   /* >= sqrt(1+t^2) */
    return !(cz + r < NEAR_Z || cz - r > fog_end || cx - r * kx > cz * tx || -cx - r * kx > cz * tx ||
             cy - r * ky > cz * ty || -cy - r * ky > cz * ty);
}

/* Draw a mesh in a pose. Returns 0 when the whole mesh is outside the view and was skipped. */
int g3d_draw_pose(const Mesh *cm, const Pose *ps) {
    if ((cm->material & 255) >= MAT_GLOW_ADD && !tough_gpu) return 0;          /* glow: the GPU's alone */
    Mesh *m = (Mesh *)cm;
    if (m->nverts == 0) return 0;
    g3d_mesh_ready(m);
    /* frustum culling with the bounding sphere */
    f32 smax = (f32)max64(max64(abs64(ps->uvs[0]), abs64(ps->uvs[1])), abs64(ps->uvs[2])) / FX;
    f32 r = (f32)m->radius / FX * smax;
    view(ps->x, ps->y, ps->z);
    f32 cx = (f32)g3d_vx / FX, cy = (f32)g3d_vy / FX, cz = (f32)g3d_vz / FX;
    f32 tx = gfx_w * 0.5f / (f32)g3d_focal, ty = gfx_h * 0.5f / (f32)g3d_focal;
    f32 kx = 1.0f + tx * 0.5f + tx * tx * 0.25f, ky = 1.0f + ty * 0.5f + ty * ty * 0.25f;   /* >= sqrt(1+t^2) */
    if (cz + r < NEAR_Z || cz - r > fog_end || cx - r * kx > cz * tx || -cx - r * kx > cz * tx ||
        cy - r * ky > cz * ty || -cy - r * ky > cz * ty) {
        g3d_culled++;
        if (tough_gpu && !m->gpu && cz - r <= fog_end && prefetch_spent < tough_prefetch_us) {
            i64 t = plat_now_us();                         /* out of view, within reach: its GPU copy made now, */
            gpu_mesh_prepare(m);                           /* so turning round does not make hundreds at once */
            prefetch_spent += plat_now_us() - t;
        }
        return 0;
    }
    g3d_objects++;
    if (tough_gpu) {
        /* model -> view on the GPU: rows of V * M, translation V * (position - camera) */
        f32 vcy = (f32)cam_cy / FX, vsy = (f32)cam_sy / FX, vcp = (f32)cam_cp / FX, vsp = (f32)cam_sp / FX;
        f32 V[3][3] = {{vcy, 0, -vsy}, {-vsp * vsy, vcp, -vsp * vcy}, {vcp * vsy, vsp, vcp * vcy}};
        f32 dx = (f32)(ps->x - cam_x) / FX, dy = (f32)(ps->y - cam_y) / FX, dz = (f32)(ps->z - cam_z) / FX;
        GpuMeshCmd *c = gfx_cmd_push(g3d_exec_gpu_mesh, 0, gfx_h - 1, sizeof *c);
        c->mesh = m;
        f32 *rows[3] = {c->inst.r0, c->inst.r1, c->inst.r2};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                f32 v = 0;
                for (int k = 0; k < 3; k++) v += V[i][k] * (f32)ps->m[k * 3 + j];
                rows[i][j] = v / FX;
            }
            rows[i][3] = V[i][0] * dx + V[i][1] * dy + V[i][2] * dz;
        }
        f32 L[3] = {(f32)light_x / FX, (f32)light_y / FX, (f32)light_z / FX};
        for (int j = 0; j < 3; j++)                          /* light in model space: N^T * L */
            c->inst.light[j] = ((f32)ps->n[j] * L[0] + (f32)ps->n[3 + j] * L[1] + (f32)ps->n[6 + j] * L[2]) / FX;
        c->inst.light[3] = m->texture ? (f32)(m->texture->tiles_x > 1 ? m->texture->tiles_x : 1) : 0.0f;
        c->inst.tint[0] = (f32)(ps->tint >> 16 & 255) / 255;
        c->inst.tint[1] = (f32)(ps->tint >> 8 & 255) / 255;
        c->inst.tint[2] = (f32)(ps->tint & 255) / 255;
        c->inst.tint[3] = 1;
        for (int i = 0; i < 3; i++) c->inst.scale[i] = (f32)ps->uvs[i] / FX;
        c->inst.scale[3] = m->texture && m->texture->tiles_y > 1 ? (f32)m->texture->tiles_y : 1.0f;
        c->inst.world[0] = (f32)ps->x / FX;
        c->inst.world[1] = (f32)ps->y / FX;
        c->inst.world[2] = (f32)ps->z / FX;
        c->inst.world[3] = (f32)((ps->matp ? ps->matp - 1 : m->material) & 255);   /* the draw's own paint, or the mesh's */
        g3d_tris += m->ntris;
        return 1;
    }
    if (m->nverts > vbuf_cap) {
        vbuf_cap = m->nverts * 2;
        vbuf = plat_alloc(sizeof(VVert) * (usize)vbuf_cap);
    }
    int lit = (m->material & 255) != MAT_EMISSIVE;                    /* emissive: its own colour, no light needed */
    i64 amb = lit ? ambient : 256, diffuse = lit ? (256 - ambient) * sun_k >> 16 : 0;
    int all_in = 1;
    const i64 *M = ps->m, *N = ps->n;
    for (int k = 0; k < m->nverts; k++) {
        const Vertex *v = &m->verts[k];
        i64 wx = (M[0] * v->x + M[1] * v->y + M[2] * v->z) >> 16;
        i64 wy = (M[3] * v->x + M[4] * v->y + M[5] * v->z) >> 16;
        i64 wz = (M[6] * v->x + M[7] * v->y + M[8] * v->z) >> 16;
        i64 nx = (N[0] * v->nx + N[1] * v->ny + N[2] * v->nz) >> 16;
        i64 ny = (N[3] * v->nx + N[4] * v->ny + N[5] * v->nz) >> 16;
        i64 nz = (N[6] * v->nx + N[7] * v->ny + N[8] * v->nz) >> 16;
        i64 d = (nx * light_x + ny * light_y + nz * light_z) >> 16;
        view(ps->x + wx, ps->y + wy, ps->z + wz);
        VVert *o = &vbuf[k];
        o->x = (f32)g3d_vx / FX;
        o->y = (f32)g3d_vy / FX;
        o->z = (f32)g3d_vz / FX;
        o->l = (f32)(amb + (max64(d, 0) * diffuse >> 16));
        o->u = (f32)fmul(v->u, uv_scale(ps, v->uvax & 3)) / FX;
        o->v = (f32)fmul(v->v, uv_scale(ps, v->uvax >> 2 & 3)) / FX;
        if (o->z < NEAR_Z) all_in = 0;
    }
    int first = ntris;
    for (int t = 0; t < m->ntris; t++) {
        const Tri *tr = &m->tris[t];
        const VVert *a = &vbuf[tr->a], *b = &vbuf[tr->b], *c = &vbuf[tr->c];
        const Image *tex = m->texture && !((m->verts[tr->a].uvax | m->verts[tr->b].uvax | m->verts[tr->c].uvax) & UV_FLAT)
                               ? m->texture : 0;
        u32 color = tr->color;
        if (m->verts[tr->a].color | m->verts[tr->b].color | m->verts[tr->c].color) {   /* vertex colours: their mean */
            u32 cs[3] = {m->verts[tr->a].color, m->verts[tr->b].color, m->verts[tr->c].color}, r = 0, gg = 0, bb = 0;
            for (int k = 0; k < 3; k++) {
                u32 cc = cs[k] ? cs[k] : tr->color;
                r += cc >> 16 & 255; gg += cc >> 8 & 255; bb += cc & 255;
            }
            color = (r / 3) << 16 | (gg / 3) << 8 | bb / 3;
        }
        if (ps->tint != 0xFFFFFF) color = modulate(color, ps->tint);
        u32 tile = m->verts[tr->a].uvax >> 8 & 255;
        if (all_in || (a->z >= NEAR_Z && b->z >= NEAR_Z && c->z >= NEAR_Z)) setup_tri(a, b, c, color, tex, tile);
        else if (a->z >= NEAR_Z || b->z >= NEAR_Z || c->z >= NEAR_Z) clip_tri(a, b, c, color, tex, tile);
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

/* The original call: rotate around X by rx then around Y by ry (coarse angles), then scale along the
 * world axes, then move. Kept as is so squash-and-stretch on a spinning ball still works. */
int g3d_draw(const Mesh *m, i64 px, i64 py, i64 pz, i64 sx, i64 sy, i64 sz, i64 rx, i64 ry) {
    Pose p;
    i64 cx = fcos(rx), snx = fsin(rx), cy = fcos(ry), sny = fsin(ry);
    i64 ryx[9] = {cy, fmul(sny, snx), fmul(sny, cx), 0, cx, -snx, -sny, fmul(cy, snx), fmul(cy, cx)};
    mem_copy(p.n, ryx, sizeof ryx);
    for (int i = 0; i < 3; i++)                              /* m = diag(s) * R: scale in world space */
        for (int j = 0; j < 3; j++) p.m[i * 3 + j] = fmul(ryx[i * 3 + j], i == 0 ? sx : i == 1 ? sy : sz);
    p.x = px; p.y = py; p.z = pz;
    p.uvs[0] = sx; p.uvs[1] = sy; p.uvs[2] = sz;
    p.tint = 0xFFFFFF;
    return g3d_draw_pose(m, &p);
}

/* ---------------------------------------------------------------- meshes */

Mesh *mesh_new(int maxv, int maxt) {
    Mesh *m = plat_alloc(sizeof *m);
    m->cap_v = maxv > 0 ? maxv : 16;
    m->cap_t = maxt > 0 ? maxt : 16;
    m->verts = plat_alloc(sizeof(Vertex) * (usize)m->cap_v);
    m->tris = plat_alloc(sizeof(Tri) * (usize)m->cap_t);
    return m;
}

void mesh_free(Mesh *m) {
    if (!m) return;
    gpu_mesh_free(m->gpu);
    parts_free(m);
    plat_free(m->verts, sizeof(Vertex) * (usize)m->cap_v);
    plat_free(m->tris, sizeof(Tri) * (usize)m->cap_t);
    plat_free(m, sizeof *m);
}

int mesh_vertex_uv(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz, i64 u, i64 v, u32 uvax) {
    if (m->nverts == m->cap_v) {                             /* meshes grow as needed */
        Vertex *n = plat_alloc(sizeof(Vertex) * (usize)m->cap_v * 2);
        mem_copy(n, m->verts, sizeof(Vertex) * (usize)m->nverts);
        plat_free(m->verts, sizeof(Vertex) * (usize)m->cap_v);
        m->verts = n;
        m->cap_v *= 2;
    }
    Vertex *vx = &m->verts[m->nverts];
    vx->x = x; vx->y = y; vx->z = z;
    vx->nx = nx; vx->ny = ny; vx->nz = nz;
    vx->u = (i32)u; vx->v = (i32)v;
    vx->uvax = uvax;
    vx->color = 0;
    m->radius = 0;
    return m->nverts++;
}

int mesh_vertex(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz) {
    return mesh_vertex_uv(m, x, y, z, nx, ny, nz, 0, 0, UVAX(UVA_ONE, UVA_ONE) | UV_FLAT);
}

void mesh_vertex_color(Mesh *m, int v, u32 color) {
    if (v >= 0 && v < m->nverts) m->verts[v].color = 0xFF000000u | (color & 0xFFFFFF);
}

void mesh_tri(Mesh *m, int a, int b, int c, u32 color) {
    if (m->ntris == m->cap_t) {
        Tri *n = plat_alloc(sizeof(Tri) * (usize)m->cap_t * 2);
        mem_copy(n, m->tris, sizeof(Tri) * (usize)m->ntris);
        plat_free(m->tris, sizeof(Tri) * (usize)m->cap_t);
        m->tris = n;
        m->cap_t *= 2;
    }
    Tri *t = &m->tris[m->ntris++];
    t->a = a; t->b = b; t->c = c;
    t->color = color;
}

/* Flat-shaded triangle and quad from corner points (FX, 3 per corner). Corner order: clockwise
 * seen from the front (from outside the object), the same order mesh_add_box uses. */
static void face_normal(const i64 *a, const i64 *b, const i64 *c, i64 *n) {
    f32 ux = (f32)(b[0] - a[0]), uy = (f32)(b[1] - a[1]), uz = (f32)(b[2] - a[2]);
    f32 vx = (f32)(c[0] - a[0]), vy = (f32)(c[1] - a[1]), vz = (f32)(c[2] - a[2]);
    f32 nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    f32 len = tough_sqrtf(nx * nx + ny * ny + nz * nz);
    if (len <= 0) len = 1;
    n[0] = (i64)(nx / len * FX); n[1] = (i64)(ny / len * FX); n[2] = (i64)(nz / len * FX);
}

void mesh_add_tri(Mesh *m, const i64 *a, const i64 *b, const i64 *c, u32 color) {
    i64 n[3];
    face_normal(a, b, c, n);
    int i0 = mesh_vertex(m, a[0], a[1], a[2], n[0], n[1], n[2]);
    int i1 = mesh_vertex(m, b[0], b[1], b[2], n[0], n[1], n[2]);
    int i2 = mesh_vertex(m, c[0], c[1], c[2], n[0], n[1], n[2]);
    mesh_tri(m, i0, i1, i2, color);
}

void mesh_add_quad(Mesh *m, const i64 *a, const i64 *b, const i64 *c, const i64 *d, u32 color) {
    i64 n[3];
    face_normal(a, b, c, n);
    int i0 = mesh_vertex(m, a[0], a[1], a[2], n[0], n[1], n[2]);
    int i1 = mesh_vertex(m, b[0], b[1], b[2], n[0], n[1], n[2]);
    int i2 = mesh_vertex(m, c[0], c[1], c[2], n[0], n[1], n[2]);
    int i3 = mesh_vertex(m, d[0], d[1], d[2], n[0], n[1], n[2]);
    mesh_tri(m, i0, i1, i2, color);
    mesh_tri(m, i0, i2, i3, color);
}

/* Axis-aligned box from (x0, y0, z0) to (x1, y1, z1). With tile_w > 0 the four sides are textured with
 * the mesh texture, one repeat every tile_w x tile_h units, scaled with the pose so the texture keeps
 * its size on bigger instances; top and bottom stay flat colored. */
void mesh_add_box_tex(Mesh *m, i64 x0, i64 y0, i64 z0, i64 x1, i64 y1, i64 z1, u32 side, u32 top, i64 tile_w, i64 tile_h) {
    static const i8 faces[6][4][3] = {
        {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}},          /* -z */
        {{1, 0, 1}, {1, 1, 1}, {0, 1, 1}, {0, 0, 1}},          /* +z */
        {{0, 0, 1}, {0, 1, 1}, {0, 1, 0}, {0, 0, 0}},          /* -x */
        {{1, 0, 0}, {1, 1, 0}, {1, 1, 1}, {1, 0, 1}},          /* +x */
        {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},          /* top */
        {{0, 0, 1}, {0, 0, 0}, {1, 0, 0}, {1, 0, 1}},          /* bottom */
    };
    static const i8 normals[6][3] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    const i64 lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
    for (int f = 0; f < 6; f++) {
        int base = m->nverts;
        for (int k = 0; k < 4; k++) {
            i64 p[3];
            for (int a = 0; a < 3; a++) p[a] = faces[f][k][a] ? hi[a] : lo[a];
            i64 u = 0, v = 0;
            u32 ax = UVAX(UVA_ONE, UVA_ONE) | UV_FLAT;
            if (tile_w > 0 && f < 4) {                       /* sides: u along the wall, v down the wall */
                int ua = f < 2 ? 0 : 2;                      /* -z/+z walls run along x, -x/+x along z */
                i64 sgn = (f == 1 || f == 2) ? -1 : 1;
                u = sgn * p[ua] * FX / tile_w;
                v = -p[1] * FX / tile_h;
                ax = UVAX(ua, UVA_Y);
            }
            mesh_vertex_uv(m, p[0], p[1], p[2], normals[f][0] * FX, normals[f][1] * FX, normals[f][2] * FX, u, v, ax);
        }
        u32 c = f == 4 ? top : side;
        mesh_tri(m, base, base + 1, base + 2, c);
        mesh_tri(m, base, base + 2, base + 3, c);
    }
}

void mesh_add_box(Mesh *m, i64 x0, i64 y0, i64 z0, i64 x1, i64 y1, i64 z1, u32 side, u32 top) {
    mesh_add_box_tex(m, x0, y0, z0, x1, y1, z1, side, top, 0, 0);
}

/* Flat grid on y = 0 of n x n cells of `size`, centered; textured: one texture repeat per cell. */
Mesh *mesh_grid(int n, i64 size, u32 color, int textured) {
    Mesh *m = mesh_new((n + 1) * (n + 1), n * n * 2);
    i64 half = n * size / 2;
    for (int i = 0; i <= n; i++)
        for (int j = 0; j <= n; j++)
            mesh_vertex_uv(m, j * size - half, 0, i * size - half, 0, FX, 0, (i64)j * FX, (i64)i * FX,
                           UVAX(UVA_ONE, UVA_ONE) | (textured ? 0 : UV_FLAT));
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            int a = i * (n + 1) + j, b = a + n + 1;
            mesh_tri(m, a, b, a + 1, color);
            mesh_tri(m, a + 1, b, b + 1, color);
        }
    return m;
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
    Mesh *m = mesh_new(24, 12);
    mesh_add_box(m, -FX / 2, 0, -FX / 2, FX / 2, FX, FX / 2, side, roof);
    return m;
}
