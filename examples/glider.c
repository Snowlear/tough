/* Tough example: a glider over a big, living city, seen from behind.
 *   arrows / WASD - roll and pitch    Space - sustainer motor    C - camera    P - autopilot
 *   G - GPU / CPU    F - 60 FPS limit    +/- - resolution    F11 - full screen
 *
 * 72 x 72 blocks (5.8 km), ~20 000 buildings with textured facades, a river with bridges, parks,
 * thousands of cars on the streets and people on the sidewalks. Every texture is generated here. */
#include "tough.h"

#define CELL (80 * FX)               /* block pitch: 16 m street + 64 m block */
#define GRID 72
#define HALF (GRID * CELL / 2)
#define CH 4                         /* cells per culling chunk */
#define NCH (GRID / CH)
#define RIVER_X0 44                  /* river: two columns of cells */
#define RIVER_X1 46
#define MAX_BLD 60000
#define MAX_TREES 60000
#define NCARS 6000
#define NPEDS 16000
#define PED_KINDS 10
#define FINE_PER_RAD 41721.51f       /* fine angle units per radian */
#define PI 3.14159265f

enum { K_GLASS, K_OFFICE, K_BRICK, K_PLASTER, K_FLAT, K_KINDS };
enum { C_BLOCK, C_PARK, C_RIVER };

typedef struct { i64 x, y, z, w, h, d; u32 tint; u8 kind, roof; } Bld;   /* box from y up, centred x, z */
typedef struct { i64 x, z, s; u8 kind; } TreeT;
typedef struct { i32 b0, b1, t0, t1; i64 cx, cz, top; } Chunk;
typedef struct { i64 pos, line, lane, speed, ppos; u8 axis, dir, kind; u32 tint; } Car;   /* along x (axis 0) or z */
typedef struct { f32 t, speed; i32 cell; u8 edge, dir, kind; } Ped;

static Bld *blds;
static TreeT *trees;
static int nblds, ntrees;
static Chunk chunks[NCH * NCH];
static u8 cell_type[GRID * GRID];
static i32 cell_b0[GRID * GRID], cell_b1[GRID * GRID];
static Car cars[NCARS];
static Ped peds[NPEDS];

static Mesh *bmesh[K_KINDS], *gable, *ground, *country, *slab, *tree_mesh[3], *car_mesh[3], *ped_mesh[PED_KINDS];
static Mesh *lamp, *glider_mesh;
static Image *tex[4], *tex_ground, *tex_fields, *sun_glow, *minimap, *pano[2][3];

/* glider (float flight model) and camera */
static f32 g_x, g_y, g_z, g_yaw, g_pitch, g_roll, g_speed = 30, g_climb, g_lift;
static f32 eye[3], look[3];
static i64 pg[3], cg[3], pang[3], cang[3], peye[3], ceye[3], plook[3], clook[3];   /* FX, previous / current */
static int autopilot = 1, cam_mode, crash_timer, idle_steps, waypoint;
static f32 in_roll, in_pitch;
static f32 thermal[12][2];

/* ---------------------------------------------------------------- small helpers */

static u32 hash(u32 x) { x ^= x >> 16; x *= 0x7FEB352D; x ^= x >> 15; x *= 0x846CA68B; x ^= x >> 16; return x; }
static u32 hash2(i32 a, i32 b) { return hash((u32)a * 0x9E3779B1u ^ hash((u32)b)); }
static f32 noise(i32 a, i32 b) { return (f32)(hash2(a, b) & 1023) / 1023.0f; }   /* 0..1 */
static f32 sinr(f32 r) { return (f32)fsin_fine((i64)(r * FINE_PER_RAD)) / FX; }
static f32 cosr(f32 r) { return (f32)fcos_fine((i64)(r * FINE_PER_RAD)) / FX; }
static f32 fclamp(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static f32 fabs_(f32 v) { return v < 0 ? -v : v; }
static i64 F(f32 meters) { return (i64)(meters * FX); }
static u32 shade_rgb(u32 c, f32 k) { return rgb((i64)((c >> 16 & 255) * k), (i64)((c >> 8 & 255) * k), (i64)((c & 255) * k)); }
static u32 mix(u32 a, u32 b, f32 t) { return gfx_lerp_color(a, b, (i64)(t * 1024), 1024); }

static void pose_box(Pose *p, i64 x, i64 y, i64 z, i64 w, i64 h, i64 d, u32 tint) {
    mem_set(p, 0, sizeof *p);
    p->n[0] = p->n[4] = p->n[8] = FX;
    p->m[0] = w; p->m[4] = h; p->m[8] = d;
    p->uvs[0] = w; p->uvs[1] = h; p->uvs[2] = d;
    p->x = x; p->y = y; p->z = z;
    p->tint = tint;
}

/* add a triangle / quad from float points, turned so its front faces away from `centre` */
static void tri_out(Mesh *m, const f32 *a, const f32 *b, const f32 *c, const f32 *centre, u32 col) {
    f32 u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    f32 n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    f32 o[3] = {(a[0] + b[0] + c[0]) / 3 - centre[0], (a[1] + b[1] + c[1]) / 3 - centre[1], (a[2] + b[2] + c[2]) / 3 - centre[2]};
    i64 A[3] = {F(a[0]), F(a[1]), F(a[2])}, B[3] = {F(b[0]), F(b[1]), F(b[2])}, C[3] = {F(c[0]), F(c[1]), F(c[2])};
    if (n[0] * o[0] + n[1] * o[1] + n[2] * o[2] >= 0) mesh_add_tri(m, A, B, C, col);
    else mesh_add_tri(m, A, C, B, col);
}
static void quad_out(Mesh *m, const f32 *a, const f32 *b, const f32 *c, const f32 *d, const f32 *centre, u32 col) {
    tri_out(m, a, b, c, centre, col);
    tri_out(m, a, c, d, centre, col);
}
static void box(Mesh *m, f32 x0, f32 y0, f32 z0, f32 x1, f32 y1, f32 z1, u32 side, u32 top) {
    mesh_add_box(m, F(x0), F(y0), F(z0), F(x1), F(y1), F(z1), side, top);
}

/* ---------------------------------------------------------------- textures (all procedural) */

static Image *texture(int w, int h) { Image *t = image_new(w, h); t->opaque = 1; return t; }
static void put(Image *t, int x, int y, u32 c) { t->px[y * t->w + x] = 0xFF000000u | c; }

/* one 80 m cell of street grid: asphalt, lane lines, crosswalks, sidewalks, plaza */
static Image *make_ground(void) {
    const int N = 512;
    Image *t = texture(N, N);
    for (int py = 0; py < N; py++)
        for (int px = 0; px < N; px++) {
            f32 x = (px + 0.5f) * 80.0f / N, z = (py + 0.5f) * 80.0f / N;
            int sx = x < 8 || x > 72, sz = z < 8 || z > 72;      /* on a street running along z / along x */
            f32 n = noise(px, py) * 0.08f - 0.04f;
            u32 c;
            if (sx || sz) {
                c = shade_rgb(0x3B3E44, 1 + n);
                f32 ax = x < 8 ? x : 80 - x, az = z < 8 ? z : 80 - z;    /* distance to the street centre */
                if (sx && !sz) {                                     /* street along z */
                    if (ax < 0.25f && ax > 0.1f) c = 0xC9B866;       /* centre line */
                    if (ax > 3.9f && ax < 4.1f && (int)(z / 3) % 2 == 0) c = 0xD7D7D0;   /* lane line */
                    if ((z > 8.6f && z < 11.4f) || (z > 68.6f && z < 71.4f))
                        if ((int)(ax * 1.6f) % 2 == 0 && ax < 7.6f) c = 0xDCDCD6;         /* crosswalk */
                }
                if (sz && !sx) {                                     /* street along x */
                    if (az < 0.25f && az > 0.1f) c = 0xC9B866;
                    if (az > 3.9f && az < 4.1f && (int)(x / 3) % 2 == 0) c = 0xD7D7D0;
                    if ((x > 8.6f && x < 11.4f) || (x > 68.6f && x < 71.4f))
                        if ((int)(az * 1.6f) % 2 == 0 && az < 7.6f) c = 0xDCDCD6;
                }
            } else {
                f32 ex = x < 40 ? x - 8 : 72 - x, ez = z < 40 ? z - 8 : 72 - z, e = ex < ez ? ex : ez;
                if (e < 0.15f) c = 0xB9B6AE;                         /* curb */
                else if (e < 3) {                                    /* sidewalk slabs */
                    c = shade_rgb(0x9C9993, 1 + n);
                    f32 along = ex < ez ? z : x;
                    if (along - 1.5f * (int)(along / 1.5f) < 0.06f) c = 0x86837E;
                } else {                                             /* plaza tiles */
                    c = shade_rgb(0x85837D, 1 + n);
                    if (x - 3 * (int)(x / 3) < 0.08f || z - 3 * (int)(z / 3) < 0.08f) c = 0x75736E;
                }
            }
            put(t, px, py, c);
        }
    return t;
}

/* facades: one texture repeat covers 4 x 4 windows; colours stay neutral so a tint can give each
 * building its own hue */
static Image *make_glass(void) {
    Image *t = texture(256, 256);
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int cx = x / 64, fy = y / 64, lx = x % 64, ly = y % 64;
            f32 v = noise(cx, fy) * 0.25f;
            u32 c = mix(0xC8D6E4, 0x5B6B7D, (f32)ly / 64 * 0.9f + v * 0.4f);   /* sky reflection: light at the top */
            if (ly > 54) c = 0x3A434E;                               /* floor slab band */
            if (lx < 2 || lx > 61 || ly < 2) c = 0xB4BCC4;           /* mullions */
            put(t, x, y, c);
        }
    return t;
}

static Image *make_office(void) {
    Image *t = texture(256, 256);
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int lx = x % 64, ly = y % 64;
            f32 n = noise(x, y) * 0.06f;
            u32 c = shade_rgb(0xD2CDC3, 0.97f + n);                  /* concrete */
            if (lx > 8 && lx < 56 && ly > 12 && ly < 48) {
                c = mix(0x8FA0B0, 0x2E3741, (f32)(ly - 12) / 36);   /* window */
                if (lx == 32) c = 0x9A9890;                          /* mullion */
            }
            if (ly >= 58) c = shade_rgb(0xBDB8AE, 1 + n);            /* floor band */
            put(t, x, y, c);
        }
    return t;
}

static Image *make_brick(void) {
    Image *t = texture(256, 256);
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int row = y / 5, off = (row & 1) * 7, bx = (x + off) / 14;
            u32 c = shade_rgb(0x8E5444, 0.85f + noise(bx, row) * 0.3f);
            if (y % 5 == 4 || (x + off) % 14 == 13) c = 0xA59C92;    /* mortar */
            int lx = x % 128, ly = y % 128;                          /* 2 x 2 windows */
            if (lx > 38 && lx < 90 && ly > 30 && ly < 100) {
                c = mix(0x7E8C99, 0x252B33, (f32)(ly - 30) / 70);
                if (lx < 43 || lx > 85 || ly < 35 || lx == 64) c = 0xE8E4DC;   /* white frame */
            }
            if (lx > 34 && lx < 94 && ly >= 100 && ly < 105) c = 0xC9C2B6;      /* sill */
            put(t, x, y, c);
        }
    return t;
}

static Image *make_plaster(void) {
    Image *t = texture(256, 256);
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int lx = x % 128, ly = y % 128;
            u32 c = shade_rgb(0xE6E0D2, 0.96f + noise(x / 2, y / 2) * 0.06f);
            if (lx > 36 && lx < 92 && ly > 26 && ly < 96) {
                c = mix(0x95A5B3, 0x2B323A, (f32)(ly - 26) / 70);
                if (lx < 40 || lx > 88 || ly < 30) c = 0xF4F1EA;
            }
            if (lx > 26 && lx < 102 && ly > 96 && ly < 110) c = (ly == 97) ? 0xBDB6A8 : 0xD6D0C2;   /* balcony */
            if (ly > 122) c = 0xCFC8BA;                                                           /* floor line */
            put(t, x, y, c);
        }
    return t;
}

/* farmland around the city: fields of different crops, hedges, dirt roads; repeats every 480 m */
static Image *make_fields(void) {
    static const u32 crops[] = {0x6F8F4E, 0x8A9A56, 0xA59C62, 0x5E7D45, 0x7F8A50, 0x96A86A, 0x6B7A4A, 0xB0A46E};
    Image *t = texture(256, 256);
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int fx = x / 64, fy = y / 43, lx = x % 64, ly = y % 43;
            u32 c = crops[hash2(fx, fy) & 7];
            if (hash2(fx, fy) & 8) c = shade_rgb(c, (x / 3) % 2 ? 1.04f : 0.96f);     /* furrows */
            c = shade_rgb(c, 0.95f + noise(x, y) * 0.1f);
            if (lx < 2 || ly < 2) c = 0x4C6238;                               /* hedges */
            if (x < 3 || y < 3) c = 0x9A8F78;                                 /* dirt roads */
            put(t, x, y, c);
        }
    return t;
}

/* soft round glow for the sun */
static Image *make_glow(int r) {
    Image *t = image_new(r * 2, r * 2);
    for (int y = 0; y < r * 2; y++)
        for (int x = 0; x < r * 2; x++) {
            f32 dx = (x - r + 0.5f) / r, dy = (y - r + 0.5f) / r, d = dx * dx + dy * dy;
            f32 a = d >= 1 ? 0 : (1 - d) * (1 - d) * 0.55f;
            t->px[y * t->w + x] = (u32)(a * 255) << 24 | 0xFFF8E6;
        }
    return t;
}

/* distant mountains: one full turn of horizon split into tiles, two hazy layers */
#define PANO_W 6144
#define PANO_H 256
static void make_panorama(void) {
    for (int layer = 0; layer < 2; layer++)
        for (int k = 0; k < 3; k++) {
            Image *t = image_new(PANO_W / 3, PANO_H);
            u32 col = layer == 0 ? 0x9AABBE : 0x8596AA;
            for (int x = 0; x < t->w; x++) {
                i64 a = (i64)(k * t->w + x) * (1024 << 8) / PANO_W;     /* fine angle around the horizon */
                f32 h = layer == 0 ? 70 + 50 * (f32)fsin_fine(a * 3 + 9000) / FX + 30 * (f32)fsin_fine(a * 7 + 1234) / FX
                                   : 35 + 30 * (f32)fsin_fine(a * 5 + 4000) / FX + 14 * (f32)fsin_fine(a * 13) / FX;
                h += (f32)fsin_fine(a * 29 + layer * 777) / FX * 6;
                for (int y = 0; y < PANO_H; y++) {
                    f32 top = PANO_H - h;
                    if (y < top) continue;
                    f32 shade = 1 - (y - top) / (h + 1) * 0.12f;
                    t->px[y * t->w + x] = 0xFF000000u | shade_rgb(col, shade);
                }
            }
            pano[layer][k] = t;
        }
}

/* ---------------------------------------------------------------- models */

static Mesh *make_building(int kind) {
    static const u32 roofs[4] = {0x4B5159, 0x6B6E73, 0x5B5652, 0x77736D};
    static const i64 tw[4] = {6 * FX, 8 * FX, 6 * FX, 6 * FX}, th[4] = {(i64)(14.4 * FX), (i64)(14.4 * FX), 6 * FX, 6 * FX};
    Mesh *m = mesh_new(24, 12);
    m->texture = tex[kind];
    mesh_add_box_tex(m, -FX / 2, 0, -FX / 2, FX / 2, FX, FX / 2, 0xFFFFFF, roofs[kind], tw[kind], th[kind]);
    return m;
}

static Mesh *make_gable(void) {                     /* pitched roof over a unit box, ridge along x */
    Mesh *m = mesh_new(18, 8);
    f32 c[3] = {0, 0.3f, 0}, a[3] = {-0.5f, 0, -0.5f}, b[3] = {0.5f, 0, -0.5f}, d[3] = {0.5f, 0, 0.5f}, e[3] = {-0.5f, 0, 0.5f};
    f32 r0[3] = {-0.5f, 1, 0}, r1[3] = {0.5f, 1, 0};
    quad_out(m, a, r0, r1, b, c, 0xFFFFFF);
    quad_out(m, d, r1, r0, e, c, 0xFFFFFF);
    tri_out(m, e, r0, a, c, 0xE8E2D6);
    tri_out(m, b, r1, d, c, 0xE8E2D6);
    return m;
}

static Mesh *make_tree(int kind) {
    Mesh *m = mesh_new(64, 32);
    box(m, -0.16f, 0, -0.16f, 0.16f, kind == 1 ? 1.6f : 2.4f, 0.16f, 0x5A4636, 0x5A4636);
    if (kind == 1) {                                 /* conifer: two stacked pyramids */
        for (int s = 0; s < 2; s++) {
            f32 y0 = 1.4f + s * 2.2f, r = 2.0f - s * 0.6f, top = y0 + 3.4f - s * 0.4f;
            f32 c[3] = {0, y0 + 0.5f, 0}, ap[3] = {0, top, 0};
            f32 p[4][3] = {{-r, y0, -r}, {r, y0, -r}, {r, y0, r}, {-r, y0, r}};
            for (int i = 0; i < 4; i++) tri_out(m, p[i], ap, p[(i + 1) % 4], c, s ? 0x2F5A36 : 0x2A5131);
            quad_out(m, p[0], p[1], p[2], p[3], ap, 0x24452A);
        }
    } else {                                         /* broadleaf: two crossed octahedra */
        f32 cy = kind == 0 ? 4.4f : 3.6f, r = kind == 0 ? 2.6f : 2.0f, hy = kind == 0 ? 2.3f : 1.8f;
        for (int s = 0; s < 2; s++) {
            f32 a = s * 0.785f, rr = s ? r * 0.85f : r;
            f32 c[3] = {0, cy, 0}, top[3] = {0, cy + hy, 0}, bot[3] = {0, cy - hy * 0.8f, 0};
            f32 p[4][3];
            for (int i = 0; i < 4; i++) {
                p[i][0] = rr * cosr(a + i * PI / 2);
                p[i][1] = cy + (s ? 0.4f : 0);
                p[i][2] = rr * sinr(a + i * PI / 2);
            }
            for (int i = 0; i < 4; i++) {
                tri_out(m, p[i], top, p[(i + 1) % 4], c, i & 1 ? 0x467C3C : 0x3D7135);
                tri_out(m, p[i], p[(i + 1) % 4], bot, c, 0x335F2D);
            }
        }
    }
    return m;
}

static Mesh *make_car(int kind) {
    Mesh *m = mesh_new(128, 64);
    const u32 body = 0xFFFFFF, glass = 0x2B3138, tyre = 0x161616, head = 0xF2F0D8, tail = 0xA8101C;
    f32 L = kind == 2 ? 6.0f : kind == 1 ? 2.6f : 2.15f, W = kind == 2 ? 1.25f : kind == 1 ? 0.98f : 0.88f;
    if (kind == 0) {                                 /* sedan */
        box(m, -W, 0.32f, -L, W, 0.92f, L, body, body);
        box(m, -W * 0.92f, 0.92f, -1.05f, W * 0.92f, 1.42f, 0.85f, glass, body);
    } else if (kind == 1) {                          /* van */
        box(m, -W, 0.32f, -L, W, 2.15f, L, body, body);
        box(m, -W * 1.01f, 1.25f, 1.6f, W * 1.01f, 1.95f, L * 1.005f, glass, glass);
    } else {                                         /* bus */
        box(m, -W, 0.35f, -L, W, 3.05f, L, body, body);
        box(m, -W * 1.01f, 1.55f, -L + 0.6f, W * 1.01f, 2.55f, L - 1.2f, glass, glass);
        box(m, -W * 1.01f, 1.0f, L - 1.0f, W * 1.01f, 2.6f, L * 1.004f, glass, glass);
    }
    f32 wz = L - 0.75f, wx = W + 0.02f;
    for (int s = -1; s <= 1; s += 2)
        for (int f = -1; f <= 1; f += 2)
            box(m, s > 0 ? wx - 0.24f : -wx, 0, f * wz - 0.34f, s > 0 ? wx : -wx + 0.24f, 0.66f, f * wz + 0.34f, tyre, tyre);
    for (int s = -1; s <= 1; s += 2) {
        box(m, s * W * 0.72f - 0.14f, 0.62f, L, s * W * 0.72f + 0.14f, 0.78f, L + 0.03f, head, head);
        box(m, s * W * 0.72f - 0.14f, 0.66f, -L - 0.03f, s * W * 0.72f + 0.14f, 0.82f, -L, tail, tail);
    }
    return m;
}

static Mesh *make_person(int k) {
    static const u32 shirts[PED_KINDS] = {0x2F4F7F, 0xC8C8C8, 0x7A2433, 0x3E6B48, 0x222222, 0xD9D2C0, 0x5A3F7A, 0x1F6F8B, 0x8B8B2F, 0xB24A5B};
    static const u32 pants[4] = {0x26303D, 0x1C1C1C, 0x5D5448, 0x3A4A60};
    static const u32 skins[4] = {0xE3BC9A, 0xC68E64, 0x8D5A3B, 0xF1D3BA};
    Mesh *m = mesh_new(72, 36);
    u32 pc = pants[k % 4], sc = skins[(k * 3) % 4], sh = shirts[k];
    box(m, -0.2f, 0, -0.1f, -0.03f, 0.84f, 0.1f, pc, pc);
    box(m, 0.03f, 0, -0.1f, 0.2f, 0.84f, 0.1f, pc, pc);
    box(m, -0.23f, 0.84f, -0.13f, 0.23f, 1.46f, 0.13f, sh, sh);
    box(m, -0.31f, 0.9f, -0.07f, -0.23f, 1.42f, 0.07f, sh, sh);
    box(m, 0.23f, 0.9f, -0.07f, 0.31f, 1.42f, 0.07f, sh, sh);
    box(m, -0.11f, 1.5f, -0.11f, 0.11f, 1.76f, 0.11f, sc, sc);
    return m;
}

static Mesh *make_lamp(void) {
    Mesh *m = mesh_new(48, 24);
    box(m, -0.07f, 0, -0.07f, 0.07f, 7.2f, 0.07f, 0x55595F, 0x55595F);
    box(m, -0.05f, 7.0f, 0, 0.05f, 7.12f, 1.6f, 0x55595F, 0x55595F);
    box(m, -0.18f, 6.85f, 1.35f, 0.18f, 7.0f, 1.9f, 0xF3F1E2, 0x55595F);
    return m;
}

/* sailplane, nose towards +z: lofted fuselage, tapered high wing, T-tail */
static Mesh *make_glider(void) {
    Mesh *m = mesh_new(512, 256);
    const u32 white = 0xF3F5F7, glass = 0x22303D, accent = 0x1F3A7A;
    static const f32 sec[][4] = {   /* z, half width, half height, centre y */
        {-6.1f, 0.07f, 0.10f, 0.42f}, {-4.2f, 0.16f, 0.20f, 0.33f}, {-2.0f, 0.30f, 0.36f, 0.22f},
        {-0.2f, 0.40f, 0.50f, 0.12f}, {1.2f, 0.38f, 0.48f, 0.05f}, {2.4f, 0.26f, 0.32f, -0.02f}, {3.1f, 0.12f, 0.15f, -0.06f}};
    const int NS = 7, NR = 8;
    f32 ring[7][8][3];
    for (int s = 0; s < NS; s++)
        for (int i = 0; i < NR; i++) {
            f32 a = i * 2 * PI / NR + PI / NR;
            ring[s][i][0] = sec[s][1] * cosr(a);
            ring[s][i][1] = sec[s][3] + sec[s][2] * sinr(a);
            ring[s][i][2] = sec[s][0];
        }
    for (int s = 0; s + 1 < NS; s++)
        for (int i = 0; i < NR; i++) {
            int j = (i + 1) % NR;
            f32 c[3] = {0, (sec[s][3] + sec[s + 1][3]) / 2, (sec[s][0] + sec[s + 1][0]) / 2};
            int top = i == 1 || i == 2;                          /* the two upper panels */
            u32 col = top && sec[s][0] >= -0.3f && sec[s][0] < 2.3f ? glass : white;
            if (s == 0 && (i == 3 || i == 0)) col = accent;
            quad_out(m, ring[s][i], ring[s][j], ring[s + 1][j], ring[s + 1][i], c, col);
        }
    f32 nose[3] = {0, -0.07f, 3.45f}, tailp[3] = {0, 0.44f, -6.25f}, cn[3] = {0, -0.05f, 3.0f}, ct[3] = {0, 0.42f, -5.9f};
    for (int i = 0; i < NR; i++) {
        tri_out(m, ring[NS - 1][i], ring[NS - 1][(i + 1) % NR], nose, cn, white);
        tri_out(m, ring[0][i], ring[0][(i + 1) % NR], tailp, ct, white);
    }
    /* wings: three tapering panels a side, a little dihedral, blue tips */
    static const f32 wing[][3] = {{0.3f, 3.0f, 1.05f}, {3.0f, 5.6f, 0.85f}, {5.6f, 7.4f, 0.58f}};
    for (int side = -1; side <= 1; side += 2)
        for (int k = 0; k < 3; k++) {
            f32 x0 = wing[k][0], x1 = wing[k][1], ch = wing[k][2], y = 0.48f + x0 * 0.05f;
            f32 a = side * x0, b = side * x1;
            box(m, a < b ? a : b, y, 0.42f - ch, a < b ? b : a, y + 0.11f, 0.42f, k == 2 ? accent : white, k == 2 ? accent : white);
        }
    box(m, -0.05f, 0.4f, -6.2f, 0.05f, 1.95f, -5.1f, white, white);          /* fin */
    box(m, -0.06f, 1.55f, -6.25f, 0.06f, 1.95f, -5.35f, accent, accent);     /* fin top band */
    box(m, -1.75f, 1.95f, -6.35f, 1.75f, 2.03f, -5.7f, white, white);        /* stabilizer on top */
    return m;
}

/* ---------------------------------------------------------------- city */

static f32 cell_x0(int gx) { return gx * 80.0f - (f32)GRID * 40; }

static void add_bld(f32 x, f32 y, f32 z, f32 w, f32 h, f32 d, int kind, u32 tint, int roof) {
    if (nblds >= MAX_BLD) return;
    Bld *b = &blds[nblds++];
    b->x = F(x); b->y = F(y); b->z = F(z); b->w = F(w); b->h = F(h); b->d = F(d);
    b->kind = (u8)kind; b->tint = tint; b->roof = (u8)roof;
}

static void add_tree(f32 x, f32 z, int kind, f32 s) {
    if (ntrees >= MAX_TREES) return;
    TreeT *t = &trees[ntrees++];
    t->x = F(x); t->z = F(z); t->s = F(s); t->kind = (u8)kind;
}

static u32 pick(const u32 *list, int n) { return list[rand_range(0, n - 1)]; }

static void build_cell(int gx, int gz) {
    static const u32 glass_t[] = {0xA9C4E8, 0xA2D8D0, 0xC8CDD3, 0xD2C9B4, 0x8C99A8, 0xB8C9DE};
    static const u32 office_t[] = {0xFFFFFF, 0xEFE6D6, 0xD9DEE4, 0xC4C4C4, 0xE8E0D0};
    static const u32 brick_t[] = {0xFFFFFF, 0xE4D2C8, 0xC9B3A6, 0xF0E6DC, 0xD6C4BC};
    static const u32 plaster_t[] = {0xFFFFFF, 0xF2E8D0, 0xD8E4EC, 0xEAD8DE, 0xDCE8D4, 0xEEE4C8};
    int ci = gz * GRID + gx;
    f32 x0 = cell_x0(gx), z0 = cell_x0(gz), cx = x0 + 40, cz = z0 + 40;
    cell_b0[ci] = nblds;
    if (cell_type[ci] == C_RIVER) { cell_b1[ci] = nblds; return; }
    if (cell_type[ci] == C_PARK) {
        int n = (int)rand_range(28, 46);
        for (int i = 0; i < n; i++)
            add_tree(x0 + 13 + (f32)rand_range(0, 540) / 10, z0 + 13 + (f32)rand_range(0, 540) / 10,
                     (int)rand_range(0, 2), 0.8f + (f32)rand_range(0, 50) / 100);
        cell_b1[ci] = nblds;
        return;
    }
    f32 dx = cx + 350, dz = cz + 250, d = tough_sqrtf(dx * dx + dz * dz);
    if (d < 650) {                                   /* downtown: podium, tower, crown */
        f32 t = 1 - d / 650;
        f32 ph = 10 + (f32)rand_range(0, 14), pw = 46 + (f32)rand_range(0, 10), pd = 46 + (f32)rand_range(0, 10);
        add_bld(cx, 0, cz, pw, ph, pd, rand_range(0, 3) ? K_OFFICE : K_GLASS, pick(office_t, 5), 0);
        int towers = rand_range(0, 9) < 3 ? 2 : 1;
        for (int k = 0; k < towers; k++) {
            f32 h = 70 + t * t * 220 + (f32)rand_range(0, 60) * (0.4f + t);
            f32 tw = towers == 2 ? 18 + (f32)rand_range(0, 6) : 24 + (f32)rand_range(0, 12);
            f32 td = towers == 2 ? 18 + (f32)rand_range(0, 6) : 24 + (f32)rand_range(0, 12);
            f32 tx = towers == 2 ? cx + (k ? 12 : -12) : cx, tz = cz + (f32)rand_range(-4, 4);
            u32 tint = pick(glass_t, 6);
            int kind = rand_range(0, 9) < 7 ? K_GLASS : K_OFFICE;
            add_bld(tx, ph, tz, tw, h, td, kind, tint, 0);
            f32 ch = 6 + (f32)rand_range(0, 14);
            add_bld(tx, ph + h, tz, tw * 0.68f, ch, td * 0.68f, kind, tint, 0);
            add_bld(tx, ph + h + ch, tz, tw * 0.3f, 2.5f, td * 0.3f, K_FLAT, 0x7D8086, 0);
            if (h > 200) add_bld(tx, ph + h + ch + 2.5f, tz, 0.8f, 26, 0.8f, K_FLAT, 0xB8BCC2, 0);   /* antenna */
        }
    } else if (d < 1700) {                           /* midtown: four buildings a block */
        f32 t = 1 - (d - 650) / 1050;
        for (int i = 0; i < 4; i++) {
            if (rand_range(0, 99) < 8) continue;
            f32 px = x0 + 11 + (i & 1) * 29 + 14.5f, pz = z0 + 11 + (i >> 1) * 29 + 14.5f;
            f32 w = 18 + (f32)rand_range(0, 8), dd = 18 + (f32)rand_range(0, 8);
            f32 h = 12 + t * 45 + (f32)rand_range(0, 28);
            int r = (int)rand_range(0, 99), kind = r < 55 ? K_OFFICE : r < 70 ? K_GLASS : K_PLASTER;
            u32 tint = kind == K_GLASS ? pick(glass_t, 6) : kind == K_OFFICE ? pick(office_t, 5) : pick(plaster_t, 6);
            add_bld(px + (f32)rand_range(-2, 2), 0, pz + (f32)rand_range(-2, 2), w, h, dd, kind, tint, 0);
        }
    } else {                                         /* residential: nine houses, gardens, street trees */
        for (int i = 0; i < 9; i++) {
            f32 px = x0 + 11 + (i % 3) * 19.33f + 9.7f, pz = z0 + 11 + (i / 3) * 19.33f + 9.7f;
            if (rand_range(0, 99) < 12) { add_tree(px, pz, (int)rand_range(0, 2), 0.9f); continue; }
            f32 w = 9 + (f32)rand_range(0, 5), dd = 9 + (f32)rand_range(0, 5), h = 6 + (f32)rand_range(0, 7);
            int kind = rand_range(0, 1) ? K_BRICK : K_PLASTER;
            add_bld(px, 0, pz, w, h, dd, kind, kind == K_BRICK ? pick(brick_t, 5) : pick(plaster_t, 6),
                    rand_range(0, 99) < 65);
        }
    }
    if (d >= 650)                                    /* street trees along the sidewalks */
        for (int e = 0; e < 4; e++)
            for (f32 s = 14; s < 68; s += 11) {
                if (rand_range(0, 99) < 45) continue;
                f32 x = e < 2 ? x0 + s : (e == 2 ? x0 + 9.6f : x0 + 70.4f);
                f32 z = e < 2 ? (e == 0 ? z0 + 9.6f : z0 + 70.4f) : z0 + s;
                add_tree(x, z, 2, 0.75f + (f32)rand_range(0, 25) / 100);
            }
    cell_b1[ci] = nblds;
}

static void build_city(void) {
    blds = plat_alloc(sizeof(Bld) * MAX_BLD);
    trees = plat_alloc(sizeof(TreeT) * MAX_TREES);
    for (int gz = 0; gz < GRID; gz++)
        for (int gx = 0; gx < GRID; gx++) {
            int ci = gz * GRID + gx;
            f32 dx = cell_x0(gx) + 40 + 350, dz = cell_x0(gz) + 40 + 250;
            if (gx >= RIVER_X0 && gx < RIVER_X1) cell_type[ci] = C_RIVER;
            else if (gx >= 20 && gx < 23 && gz >= 40 && gz < 45) cell_type[ci] = C_PARK;   /* a central park */
            else if (dx * dx + dz * dz > 500 * 500 && rand_range(0, 99) < 5) cell_type[ci] = C_PARK;
        }
    for (int c = 0; c < NCH * NCH; c++) {            /* generate chunk by chunk so each chunk is a range */
        Chunk *k = &chunks[c];
        int qx = c % NCH, qz = c / NCH;
        k->b0 = nblds;
        k->t0 = ntrees;
        for (int gz = qz * CH; gz < qz * CH + CH; gz++)
            for (int gx = qx * CH; gx < qx * CH + CH; gx++) build_cell(gx, gz);
        k->b1 = nblds;
        k->t1 = ntrees;
        k->cx = F(cell_x0(qx * CH) + CH * 40);
        k->cz = F(cell_x0(qz * CH) + CH * 40);
        k->top = 10 * FX;
        for (int i = k->b0; i < k->b1; i++) k->top = max64(k->top, blds[i].y + blds[i].h);
    }
}

/* highest roof under (x, z), for collisions; metres */
static f32 roof_at(f32 x, f32 z) {
    int gx = (int)((x + GRID * 40) / 80), gz = (int)((z + GRID * 40) / 80);
    if (gx < 0 || gz < 0 || gx >= GRID || gz >= GRID) return 0;
    f32 top = 0;
    int ci = gz * GRID + gx;
    for (int i = cell_b0[ci]; i < cell_b1[ci]; i++) {
        const Bld *b = &blds[i];
        f32 bx = (f32)b->x / FX, bz = (f32)b->z / FX, hw = (f32)b->w / FX / 2 + 1, hd = (f32)b->d / FX / 2 + 1;
        if (fabs_(x - bx) < hw && fabs_(z - bz) < hd) {
            f32 t = (f32)(b->y + b->h) / FX;
            if (t > top) top = t;
        }
    }
    return top;
}

/* ---------------------------------------------------------------- traffic and people */

static void init_traffic(void) {
    for (int i = 0; i < NCARS; i++) {
        Car *c = &cars[i];
        c->axis = (u8)rand_range(0, 1);
        int line;
        do line = (int)rand_range(1, GRID - 1);
        while (c->axis == 1 && line >= RIVER_X0 && line <= RIVER_X1);   /* no streets along z in the river */
        c->line = (i64)line * CELL - HALF;
        c->dir = (u8)rand_range(0, 1);
        c->lane = F(rand_range(0, 1) ? 2.0f : 5.8f);
        c->pos = c->ppos = rand_range(-HALF / FX, HALF / FX) * FX;
        int r = (int)rand_range(0, 99);
        c->kind = (u8)(r < 80 ? 0 : r < 93 ? 1 : 2);
        c->speed = F(c->kind == 2 ? 8 : 9 + (f32)rand_range(0, 80) / 10) / 60;
        static const u32 paint[] = {0xF2F2F2, 0x1C1D20, 0xA7ACB2, 0x5C6068, 0x1F3B66, 0x8E1A24, 0x234A36, 0xD9D3C3, 0x3D5A80};
        c->tint = c->kind == 2 ? 0x2E6FA8 : paint[rand_range(0, 8)];
    }
    int n = 0;
    while (n < NPEDS) {
        int ci = (int)rand_range(0, GRID * GRID - 1);
        if (cell_type[ci] == C_RIVER) continue;
        Ped *p = &peds[n++];
        p->cell = ci;
        p->edge = (u8)rand_range(0, 3);
        p->t = (f32)rand_range(0, 580) / 10;
        p->dir = (u8)rand_range(0, 1);
        p->speed = (1.1f + (f32)rand_range(0, 50) / 100) / 60;
        p->kind = (u8)rand_range(0, PED_KINDS - 1);
    }
}

static void update_traffic(void) {
    for (int i = 0; i < NCARS; i++) {
        Car *c = &cars[i];
        c->ppos = c->pos;
        c->pos += c->dir ? c->speed : -c->speed;
        if (c->pos > HALF) c->pos -= 2 * HALF, c->ppos = c->pos;
        if (c->pos < -HALF) c->pos += 2 * HALF, c->ppos = c->pos;
    }
    for (int i = 0; i < NPEDS; i++) {
        Ped *p = &peds[i];
        p->t += p->dir ? p->speed : -p->speed;
        if (p->t > 58) { p->t -= 58; p->edge = (u8)((p->edge + 1) & 3); }       /* round the corner */
        if (p->t < 0) { p->t += 58; p->edge = (u8)((p->edge + 3) & 3); }
    }
}

/* ---------------------------------------------------------------- flight */

static void init_flight(void) {
    g_x = -900; g_y = 220; g_z = -1500; g_yaw = 0.5f; g_pitch = -0.03f;
    for (int i = 0; i < 12; i++) {
        thermal[i][0] = (f32)rand_range(-2400, 2400);
        thermal[i][1] = (f32)rand_range(-2400, 2400);
    }
    if (plat_has_arg("--low")) { g_x = 1100; g_z = -600; g_y = 38; g_yaw = -1.2f; }   /* street-level test */
    eye[0] = g_x; eye[1] = g_y + 8; eye[2] = g_z - 30;
}

static const f32 route[][3] = {{-350, 260, -250}, {700, 200, 400}, {720, 160, -1600}, {-1400, 220, -900},
                               {-1200, 250, 900}, {300, 190, 1400}, {-350, 300, -250}};

static void fly(void) {
    const f32 dt = 1.0f / 60;
    int any = key_down(KEY_LEFT) || key_down(KEY_RIGHT) || key_down(KEY_UP) || key_down(KEY_DOWN) ||
              key_down(KEY_A) || key_down(KEY_D) || key_down(KEY_W) || key_down(KEY_S);
    if (any) { autopilot = 0; idle_steps = 0; } else if (++idle_steps > 600) autopilot = 1;
    f32 roll_in = 0, pitch_in = 0;
    if (autopilot) {
        const f32 *wp = route[waypoint];
        f32 dx = wp[0] - g_x, dz = wp[2] - g_z;
        if (dx * dx + dz * dz < 220 * 220) waypoint = (waypoint + 1) % 7;
        f32 want = (f32)fatan2_fine((i64)(dx * 256), (i64)(dz * 256)) / FINE_PER_RAD, err = want - g_yaw;
        while (err > PI) err -= 2 * PI;
        while (err < -PI) err += 2 * PI;
        roll_in = fclamp(err * 1.4f, -0.75f, 0.75f) / 0.95f;
        f32 alt_err = wp[1] - g_y;
        pitch_in = fclamp(alt_err * 0.004f - g_pitch * 2, -0.6f, 0.6f);
    } else {
        if (key_down(KEY_LEFT) || key_down(KEY_A)) roll_in = -1;
        if (key_down(KEY_RIGHT) || key_down(KEY_D)) roll_in = 1;
        if (key_down(KEY_UP) || key_down(KEY_W)) pitch_in = -1;     /* stick forward: nose down */
        if (key_down(KEY_DOWN) || key_down(KEY_S)) pitch_in = 1;
    }
    in_roll += (roll_in - in_roll) * 0.08f;
    in_pitch += (pitch_in - in_pitch) * 0.1f;
    g_roll += (in_roll * 0.95f - g_roll) * 2.2f * dt;
    g_pitch += in_pitch * 0.55f * dt;
    if (!autopilot && pitch_in == 0) g_pitch += (-0.04f - g_pitch) * 0.5f * dt;
    g_pitch = fclamp(g_pitch, -0.6f, 0.45f);
    f32 sr = sinr(g_roll), cr = cosr(g_roll), sp = sinr(g_pitch), cp = cosr(g_pitch);
    g_yaw += 9.81f * sr / (cr * (g_speed > 12 ? g_speed : 12)) * dt;
    while (g_yaw > PI) g_yaw -= 2 * PI;
    while (g_yaw < -PI) g_yaw += 2 * PI;
    f32 thrust = key_down(KEY_SPACE) ? 7.5f : 0;
    g_speed += (-9.81f * sp * 0.9f - (g_speed - 28) * 0.06f + thrust) * dt;
    g_speed = fclamp(g_speed, 14, 75);
    g_lift = 0;
    for (int i = 0; i < 12; i++) {
        f32 dx = thermal[i][0] - g_x, dz = thermal[i][1] - g_z, d = tough_sqrtf(dx * dx + dz * dz);
        if (d < 160) g_lift += 4.2f * (1 - d / 160);
    }
    g_climb = g_speed * sp - 0.85f + g_lift;
    g_x += sinr(g_yaw) * g_speed * cp * dt;
    g_z += cosr(g_yaw) * g_speed * cp * dt;
    g_y += g_climb * dt;
    if (g_y > 900) g_y = 900;
    f32 lim = GRID * 40 + 900.0f;                   /* far outside the city: head back */
    if (fabs_(g_x) > lim || fabs_(g_z) > lim) { autopilot = 1; waypoint = 0; }
    if (g_y < 2 || g_y < roof_at(g_x, g_z) + 0.8f) {   /* crash: start again higher up */
        crash_timer = 150;
        g_y = 260; g_pitch = 0; g_roll = 0; g_speed = 30;
        autopilot = 1;
    }
    if (crash_timer > 0) crash_timer--;
}

static void update_camera(void) {
    f32 fx = sinr(g_yaw), fz = cosr(g_yaw);
    f32 want[3];
    if (cam_mode == 0) { want[0] = g_x - fx * 17; want[1] = g_y + 4.2f; want[2] = g_z - fz * 17; }
    else if (cam_mode == 1) {
        f32 a = (f32)tough_ticks * 0.006f;
        want[0] = g_x + cosr(a) * 34; want[1] = g_y + 5; want[2] = g_z + sinr(a) * 34;
    } else { want[0] = g_x - fx * 70 + fz * 25; want[1] = g_y + 38; want[2] = g_z - fz * 70 - fx * 25; }
    f32 k = cam_mode == 1 ? 1 : 0.07f;
    for (int i = 0; i < 3; i++) eye[i] += (want[i] - eye[i]) * k;
    f32 floor_y = roof_at(eye[0], eye[2]) + 3;
    if (eye[1] < floor_y) eye[1] = floor_y;
    look[0] = g_x + fx * 6; look[1] = g_y + 1; look[2] = g_z + fz * 6;
}

/* ---------------------------------------------------------------- engine callbacks */

static void store_state(void) {
    for (int i = 0; i < 3; i++) { pg[i] = cg[i]; pang[i] = cang[i]; peye[i] = ceye[i]; plook[i] = clook[i]; }
    cg[0] = F(g_x); cg[1] = F(g_y); cg[2] = F(g_z);
    cang[0] = (i64)(g_yaw * FINE_PER_RAD); cang[1] = (i64)(g_pitch * FINE_PER_RAD); cang[2] = (i64)(g_roll * FINE_PER_RAD);
    for (int i = 0; i < 3; i++) { ceye[i] = F(eye[i]); clook[i] = F(look[i]); }
}

static void init(void) {
    rand_seed(0x61D3);
    g3d_init();
    g3d_light(-45, 70, -55);
    g3d_ambient(84);
    g3d_fog(0xB8C8D8, 600 * FX, 7000 * FX);
    tex[K_GLASS] = make_glass();
    tex[K_OFFICE] = make_office();
    tex[K_BRICK] = make_brick();
    tex[K_PLASTER] = make_plaster();
    tex_ground = make_ground();
    for (int k = 0; k < 4; k++) bmesh[k] = make_building(k);
    bmesh[K_FLAT] = mesh_box(0xFFFFFF, 0xFFFFFF);
    gable = make_gable();
    ground = mesh_grid(8, CELL, 0xFFFFFF, 1);
    ground->texture = tex_ground;
    tex_fields = make_fields();
    country = mesh_grid(40, 480 * FX, 0xFFFFFF, 1);                  /* 19 km of farmland */
    country->texture = tex_fields;
    slab = mesh_box(0xFFFFFF, 0xFFFFFF);
    for (int k = 0; k < 3; k++) tree_mesh[k] = make_tree(k);
    for (int k = 0; k < 3; k++) car_mesh[k] = make_car(k);
    for (int k = 0; k < PED_KINDS; k++) ped_mesh[k] = make_person(k);
    lamp = make_lamp();
    glider_mesh = make_glider();
    sun_glow = make_glow(120);
    make_panorama();
    build_city();
    init_traffic();
    init_flight();
    /* minimap: one pixel per 30 m */
    minimap = image_new(192, 192);
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 192; x++) {
            f32 wx = x * 30.0f - GRID * 40, wz = y * 30.0f - GRID * 40;
            int gx = (int)((wx + GRID * 40) / 80), gz = (int)((wz + GRID * 40) / 80);
            f32 lx = wx - cell_x0(gx), lz = wz - cell_x0(gz);
            int ci = gz * GRID + gx;
            u32 c = 0x4A5058;
            if (lx > 9 && lx < 71 && lz > 9 && lz < 71) {
                f32 r = roof_at(wx, wz);
                c = cell_type[ci] == C_PARK ? 0x4F7A45 : r > 0 ? rgb(110 + (i64)fclamp(r, 0, 250) / 2, 118 + (i64)fclamp(r, 0, 250) / 2, 128 + (i64)fclamp(r, 0, 250) / 2) : 0x666A70;
            }
            if (cell_type[ci] == C_RIVER) c = 0x3F6E85;
            minimap->px[y * 192 + x] = 0xD0000000u | c;
        }
    store_state();
    store_state();
}

static void update(void) {
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
    if (key_hit(KEY_C)) cam_mode = (cam_mode + 1) % 3;
    if (key_hit(KEY_P)) { autopilot = !autopilot; idle_steps = 0; }
    update_traffic();
    fly();
    update_camera();
    store_state();
}

static i64 lerp3(const i64 *p, const i64 *c, int i) { return TOUGH_LERP(p[i], c[i]); }

static void draw_sky(i64 ex, i64 ey, i64 ez) {
    i64 pitch = g3d_camera_pitch(), yaw = g3d_camera_yaw();
    int horizon = (int)clamp64(gfx_h / 2 + g3d_focal * fsin_fine(pitch) / max64(fcos_fine(pitch), 1), -gfx_h, 2 * gfx_h);
    int hz = (int)clamp64(horizon, 1, gfx_h);
    gfx_vgradient(0, hz, 0x3F6FAF, 0xC6D5E4);
    if (hz < gfx_h) gfx_rect(0, hz, gfx_w, gfx_h - hz, 0xB8C8D8);
    /* the sun, in the direction the light comes from */
    if (g3d_project(ex + F(-45 * 40), ey + F(70 * 40), ez + F(-55 * 40))) {
        gfx_sprite(sun_glow, (int)g3d_px - 120, (int)g3d_py - 120);
        gfx_circle((int)g3d_px, (int)g3d_py, (int)max64(gfx_h / 70, 4), 0xFFFBF0);
    }
    /* mountains: the panorama scrolls with the heading */
    f32 px_per_rad = PANO_W / (2 * PI);
    i64 off = (i64)((f32)yaw / FINE_PER_RAD * px_per_rad) - gfx_w / 2;
    for (int layer = 0; layer < 2; layer++) {
        i64 o = ((off % PANO_W) + PANO_W) % PANO_W;
        int base = horizon + 2 + layer * 3;
        for (i64 x = -o; x < gfx_w; x += PANO_W)
            for (int k = 0; k < 3; k++) {
                i64 sx = x + k * (PANO_W / 3);
                if (sx + PANO_W / 3 < 0 || sx >= gfx_w) continue;
                gfx_sprite(pano[layer][k], (int)sx, base - PANO_H);
            }
    }
}

static void draw_city(i64 ex, i64 ez) {
    Pose p;
    /* countryside, city ground in chunks, river */
    pose_box(&p, 0, -FX / 10, 0, FX, FX, FX, 0xFFFFFF);
    g3d_draw_pose(country, &p);
    for (int cz = 0; cz < GRID / 8; cz++)
        for (int cx = 0; cx < GRID / 8; cx++) {
            pose_box(&p, (i64)cx * 8 * CELL - HALF + 4 * CELL, 0, (i64)cz * 8 * CELL - HALF + 4 * CELL, FX, FX, FX, 0xFFFFFF);
            g3d_draw_pose(ground, &p);
        }
    i64 rx0 = (i64)RIVER_X0 * CELL - HALF, rx1 = (i64)RIVER_X1 * CELL - HALF;
    pose_box(&p, (rx0 + rx1) / 2, -F(2), 0, rx1 - rx0 - F(4), F(2.04f), 2 * HALF, 0x36667C);
    g3d_draw_pose(slab, &p);
    for (int s = 0; s < 2; s++) {                    /* embankments */
        pose_box(&p, s ? rx1 - F(1) : rx0 + F(1), -F(2), 0, F(2), F(2.35f), 2 * HALF, 0x8D8A84);
        g3d_draw_pose(slab, &p);
    }
    for (int j = 1; j < GRID; j++) {                 /* bridges where the streets cross */
        i64 z = (i64)j * CELL - HALF;
        pose_box(&p, (rx0 + rx1) / 2, -F(0.9f), z, rx1 - rx0, F(1.02f), F(15), 0x8E8C87);
        if (!g3d_draw_pose(slab, &p)) continue;
        for (int s = -1; s <= 1; s += 2) {
            pose_box(&p, (rx0 + rx1) / 2, F(0.12f), z + s * F(7.6f), rx1 - rx0, F(1.0f), F(0.3f), 0xB2AFA8);
            g3d_draw_pose(slab, &p);
        }
    }
    /* buildings, park lawns and trees, chunk by chunk */
    for (int c = 0; c < NCH * NCH; c++) {
        const Chunk *k = &chunks[c];
        i64 r = F(CH * 40 * 1.42f) + k->top / 2;
        if (!g3d_visible(k->cx, k->top / 2, k->cz, r)) continue;
        f32 ddx = (f32)(k->cx - ex) / FX, ddz = (f32)(k->cz - ez) / FX, dist = tough_sqrtf(ddx * ddx + ddz * ddz);
        for (int i = k->b0; i < k->b1; i++) {
            const Bld *b = &blds[i];
            pose_box(&p, b->x, b->y, b->z, b->w, b->h, b->d, b->tint);
            if (!g3d_draw_pose(bmesh[b->kind], &p)) continue;
            if (b->roof) {
                static const u32 roof_cols[] = {0x7A3B32, 0x5E5B58, 0x6B4A3A, 0x4E5A66};
                pose_box(&p, b->x, b->y + b->h, b->z, b->w + F(0.8f), F(3.2f), b->d + F(0.8f), roof_cols[i & 3]);
                g3d_draw_pose(gable, &p);
            } else if (dist < 650 && b->kind != K_FLAT && b->h < F(120) && b->w > F(14) && (hash((u32)i) & 3) == 0) {
                u32 h = hash((u32)i);                                    /* rooftop unit on one roof in four */
                pose_box(&p, b->x + (i64)(h & 15) * b->w / 48 - b->w / 6, b->y + b->h, b->z + (i64)(h >> 4 & 15) * b->d / 48 - b->d / 6,
                         F(3.2f), F(1.8f), F(2.4f), 0x6E7278);
                g3d_draw_pose(bmesh[K_FLAT], &p);
            }
        }
        int gx0 = (c % NCH) * CH, gz0 = (c / NCH) * CH;
        for (int gz = gz0; gz < gz0 + CH; gz++)
            for (int gx = gx0; gx < gx0 + CH; gx++)
                if (cell_type[gz * GRID + gx] == C_PARK) {
                    pose_box(&p, F(cell_x0(gx) + 40), 0, F(cell_x0(gz) + 40), F(58), F(0.12f), F(58), 0x5E8A4C);
                    g3d_draw_pose(slab, &p);
                }
        if (dist < 900)
            for (int i = k->t0; i < k->t1; i++) {
                const TreeT *t = &trees[i];
                pose_box(&p, t->x, 0, t->z, t->s, t->s, t->s, 0xFFFFFF);
                g3d_draw_pose(tree_mesh[t->kind], &p);
            }
    }
}

static void draw_street_life(i64 ex, i64 ez) {
    Pose p;
    f32 cx = (f32)ex / FX, cz = (f32)ez / FX;
    for (int i = 0; i < NCARS; i++) {                /* cars within 500 m */
        const Car *c = &cars[i];
        i64 along = TOUGH_LERP(c->ppos, c->pos), off = c->dir ? c->lane : -c->lane;
        i64 x = c->axis ? c->line + off : along, z = c->axis ? along : c->line - off;
        f32 dx = (f32)x / FX - cx, dz = (f32)z / FX - cz;
        if (dx * dx + dz * dz > 500 * 500) continue;
        i64 yaw = c->axis ? (c->dir ? 0 : 512 << 8) : (c->dir ? 256 << 8 : 768 << 8);
        pose_set(&p, x, 0, z, FX, FX, FX, yaw, 0, 0);
        p.tint = c->tint;
        g3d_draw_pose(car_mesh[c->kind], &p);
    }
    for (int i = 0; i < NPEDS; i++) {                /* people within 170 m */
        const Ped *pd = &peds[i];
        int gx = pd->cell % GRID, gz = pd->cell / GRID;
        f32 x0 = cell_x0(gx), z0 = cell_x0(gz), x, z, t = 11 + pd->t;
        if (pd->edge == 0) { x = x0 + t; z = z0 + 9.5f; }
        else if (pd->edge == 1) { x = x0 + 70.5f; z = z0 + t; }
        else if (pd->edge == 2) { x = x0 + 80 - t; z = z0 + 70.5f; }
        else { x = x0 + 9.5f; z = z0 + 80 - t; }
        f32 dx = x - cx, dz = z - cz;
        if (dx * dx + dz * dz > 170 * 170) continue;
        i64 yaw = (i64)((256 - pd->edge * 256 + (pd->dir ? 0 : 512)) & 1023) << 8;   /* +x, +z, -x, -z */
        i64 bob = (i64)(fsin_fine((i64)(t * 9000)) * 3 / 100);
        pose_set(&p, F(x), bob > 0 ? bob : -bob, F(z), FX, FX, FX, yaw, 0, 0);
        g3d_draw_pose(ped_mesh[pd->kind], &p);
    }
    int gcx = (int)((cx + GRID * 40) / 80), gcz = (int)((cz + GRID * 40) / 80);
    for (int gz = gcz - 3; gz <= gcz + 3; gz++)      /* street lamps around the camera */
        for (int gx = gcx - 3; gx <= gcx + 3; gx++) {
            if (gx < 0 || gz < 0 || gx >= GRID || gz >= GRID || cell_type[gz * GRID + gx] == C_RIVER) continue;
            f32 x0 = cell_x0(gx), z0 = cell_x0(gz);
            for (int k = 0; k < 3; k++) {
                f32 s = 18 + k * 22;
                pose_set(&p, F(x0 + s), 0, F(z0 + 8.6f), FX, FX, FX, 512 << 8, 0, 0);
                g3d_draw_pose(lamp, &p);
                pose_set(&p, F(x0 + 8.6f), 0, F(z0 + s), FX, FX, FX, 768 << 8, 0, 0);
                g3d_draw_pose(lamp, &p);
            }
        }
}

static void draw_hud(void) {
    int ts = (int)max64(gfx_h / 270, 2);
    gfx_text_shadow(14, 12, "TOUGH GLIDER", ts + 1, 0xFFFFFF);
    gfx_text_shadow(14, 14 + 6 * (ts + 1), "5.8 KM CITY  /  TEXTURED FACADES  /  TRAFFIC  /  PEOPLE", ts - 1, 0xE6EDF5);
    int y = tough_draw_stats(gfx_w - 92 * ts, 12, ts);
    int x = gfx_text_shadow(gfx_w - 92 * ts, y, "OBJECTS ", ts, 0x9FB4CC);
    gfx_text_shadow(x, y, str_int(g3d_objects), ts, 0xFFFFFF);
    /* flight instruments */
    int iy = gfx_h - 56 * ts, ix = 14 + 64 * ts + 24;
    x = gfx_text_shadow(ix, iy, "ALT ", ts + 1, 0x9FB4CC);
    x = gfx_text_shadow(x, iy, str_int((i64)g_y), ts + 1, 0xFFFFFF);
    gfx_text_shadow(x, iy, " M", ts + 1, 0x9FB4CC);
    iy += 8 * (ts + 1);
    x = gfx_text_shadow(ix, iy, "SPD ", ts + 1, 0x9FB4CC);
    x = gfx_text_shadow(x, iy, str_int((i64)(g_speed * 3.6f)), ts + 1, 0xFFFFFF);
    gfx_text_shadow(x, iy, " KM/H", ts + 1, 0x9FB4CC);
    iy += 8 * (ts + 1);
    x = gfx_text_shadow(ix, iy, "VAR ", ts + 1, 0x9FB4CC);
    x = gfx_text_shadow(x, iy, (g_climb >= 0 ? "+" : ""), ts + 1, 0xFFFFFF);
    gfx_text_shadow(x, iy, str_fixed((i64)(g_climb * 100), 1, 100), ts + 1, g_climb >= 0 ? 0x9BE58F : 0xF08A8A);
    iy += 8 * (ts + 1);
    int hdg = (int)((g_yaw * 180 / PI + 360)) % 360;
    x = gfx_text_shadow(ix, iy, "HDG ", ts + 1, 0x9FB4CC);
    gfx_text_shadow(x, iy, str_int(hdg), ts + 1, 0xFFFFFF);
    iy += 8 * (ts + 1);
    const char *mode = autopilot ? "AUTOPILOT" : "MANUAL";
    x = gfx_text_shadow(ix, iy, mode, ts, autopilot ? 0x9BE58F : 0xFFFFFF);
    if (g_lift > 0.6f) gfx_text_shadow(x + 4 * ts, iy, "THERMAL", ts, 0x9BE58F);
    /* minimap with the glider */
    int ms = 64 * ts, mx = 14, my = gfx_h - ms - 14 - 8 * ts;
    if (ms != 192) {
        gfx_rect(mx - 2, my - 2, ms + 4, ms + 4, 0x1A2230);
        for (int yy = 0; yy < ms; yy += 3) {        /* nearest-neighbour scaling, 3 px steps */
            for (int xx = 0; xx < ms; xx += 3) {
                u32 c = minimap->px[(yy * 192 / ms) * 192 + xx * 192 / ms] & 0xFFFFFF;
                gfx_rect(mx + xx, my + yy, 3, 3, c);
            }
        }
    } else gfx_sprite(minimap, mx, my);
    int gx = mx + (int)((g_x + GRID * 40) * ms / (GRID * 80.0f)), gz = my + (int)((g_z + GRID * 40) * ms / (GRID * 80.0f));
    for (int k = 0; k < 6; k++)
        gfx_rect(gx + (int)(sinr(g_yaw) * k * ts * 1.5f) - 1, gz + (int)(cosr(g_yaw) * k * ts * 1.5f) - 1, 3, 3, 0xFFFFFF);
    gfx_rect(gx - ts, gz - ts, 2 * ts + 1, 2 * ts + 1, 0xFF4D6D);
    if (crash_timer > 0) {
        const char *msg = "TOO LOW - TRY AGAIN";
        gfx_text_shadow((gfx_w - gfx_text_width(msg, ts * 3)) / 2, gfx_h / 3, msg, ts * 3, 0xFFFFFF);
    }
    const char *hint = "ARROWS/WASD: FLY  SPACE: MOTOR  C: CAMERA  P: AUTOPILOT  G: GPU/CPU  F11: FULL SCREEN";
    gfx_text_shadow((gfx_w - gfx_text_width(hint, ts)) / 2, gfx_h - 8 * ts, hint, ts, 0xFFFFFF);
}

static void draw(void) {
    g3d_begin();
    i64 ex = lerp3(peye, ceye, 0), ey = lerp3(peye, ceye, 1), ez = lerp3(peye, ceye, 2);
    g3d_camera_lookat(ex, ey, ez, lerp3(plook, clook, 0), lerp3(plook, clook, 1), lerp3(plook, clook, 2));
    draw_sky(ex, ey, ez);
    draw_city(ex, ez);
    draw_street_life(ex, ez);
    i64 yaw = pang[0] + (((cang[0] - pang[0] + (512 << 8)) & ((1024 << 8) - 1)) - (512 << 8)) * tough_alpha / FX;
    Pose p;
    pose_set(&p, lerp3(pg, cg, 0), lerp3(pg, cg, 1), lerp3(pg, cg, 2), FX, FX, FX, yaw, lerp3(pang, cang, 1),
             lerp3(pang, cang, 2));
    g3d_draw_pose(glider_mesh, &p);
    draw_hud();
}

int tough_main(void) { return tough_run("Tough - Glider", 1280, 720, init, update, draw); }
