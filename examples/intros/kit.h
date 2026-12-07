/* Candidates for Tough's intro: what they share.
 *
 * Each candidate (a_vortex.c, b_orrery.c, c_blueprint.c, d_field.c) is a few seconds drawn in code that end on
 * the machine and the words MADE WITH TOUGH. A candidate gives four functions (cand_prepare, cand_frame,
 * cand_row, cand_sound); this file gives it what they need, and player.h plays it, again and again, as a
 * program the launcher lists (examples/intro_*.c).
 *
 * How a frame is made: as light, not as colours. Every core takes bands of rows; for each row the candidate
 * fills r, g, b for every pixel as floats - a backdrop, then lines and dots of light added over it (ik_seg,
 * ik_dot: soft, any width, drawn at fractions of a pixel), then the mark (ik_mark_row: solid shapes from their
 * distances, as engine/intro.c draws them). Light may go past white: at the end a row is rolled off to the
 * screen's range, dithered, and written. The picture goes to the screen with gfx_blit, so the GPU and the CPU
 * renderer show the same thing.
 *
 * The Blueprint is the engine's intro now: engine/intro.c holds its own copy of c_blueprint.c and of what that
 * uses from this file and from shapes.h (keep c_blueprint.c and the engine's third part the same). To put
 * another candidate in its place, replace that third part (CAND_STEPS, cand_prepare, cand_frame, cand_row,
 * cand_sound) with the candidate's file and bring along the parts of this file it uses that the engine's copy
 * left out (the still backdrop, the half-size layer, ik_proj, ik_mark_place, ik_log2, ik_pow2); player.h's
 * lab_start / lab_update / lab_draw are the engine's intro_start / intro_update / intro_draw. */
#ifndef TOUGH_INTRO_KIT_H
#define TOUGH_INTRO_KIT_H
#pragma GCC diagnostic ignored "-Wunused-function"   /* no candidate uses all of what is here */
#include "tough.h"

/* The square root and the sine, in line and without a division: the shapes ask for them at every pixel, and
 * the engine's own are calls into another file. 1 / sqrt(x) is a guess from the bits, refined twice; the sine
 * is audio_sin's own curve. shapes.h is given these two under the engine's names. */
static inline f32 ik_rsqrt(f32 x) {
    union { f32 f; u32 i; } u = {x};
    u.i = 0x5F375A86u - (u.i >> 1);
    f32 y = u.f;
    y *= 1.5f - 0.5f * x * y * y;
    return y * (1.5f - 0.5f * x * y * y);
}
static inline f32 ik_sqrt(f32 x) { return x > 1e-12f ? x * ik_rsqrt(x) : 0; }
static inline f32 ik_sin(f32 x) {
    x *= 0.159154943f;                               /* in turns */
    x -= (f32)(i32)x;
    if (x < 0) x += 1;
    if (x > 0.5f) x -= 1;
    x *= 6.28318531f;                                /* -pi .. pi */
    f32 y = 1.27323954f * x - 0.405284735f * x * (x < 0 ? -x : x);
    return 0.225f * (y * (y < 0 ? -y : y) - y) + y;
}
#define tough_sqrtf ik_sqrt
#define audio_sin ik_sin
#include "shapes.h"
#undef tough_sqrtf
#undef audio_sin

#define IK_BAND 16                                   /* rows a core takes at a time */

/* a candidate gives these */
static void cand_prepare(void);                      /* once for a picture size: what it keeps for it */
static void cand_frame(f32 t);                       /* where everything is t seconds in: the lines of light, the mark */
static void cand_row(f32 *row, int y);               /* one row of the picture: r, g, b for each pixel */
static Sound *cand_sound(void);                      /* its sound, made in code (0: it has none) */

/* ---------------------------------------------------------------- small maths */

/* log2, smooth and good to a hundredth: the exponent, and a parabola through the mantissa's ends */
static inline f32 ik_log2(f32 x) {
    union { f32 f; u32 i; } v = {x};
    f32 e = (f32)(i32)((v.i >> 23) & 255) - 127;
    v.i = (v.i & 0x7FFFFF) | 0x3F800000;
    return e + (2 - 0.33333333f * v.f) * v.f - 1.66666667f;
}

/* the angle of (x, y) in turns, -0.5 .. 0.5 */
static inline f32 ik_atan2t(f32 y, f32 x) {
    f32 ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, hi = ax > ay ? ax : ay, lo = ax > ay ? ay : ax;
    f32 a = lo / (hi + 1e-20f), s = a * a;
    f32 r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return (y < 0 ? -r : r) * 0.159154943f;
}

static f32 ik_pow2(f32 x) { return audio_exp(x * 0.69314718f); }
static u32 ik_hash(u32 a, u32 b) {
    u32 h = a * 374761393u + b * 668265263u + 0x9E3779B9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static f32 ik_rnd(u32 a, u32 b) { return (ik_hash(a, b) & 0xFFFFFF) * (1 / 16777216.0f); }   /* 0 .. 1, the same each time */

/* how far something has come that speeds up smoothly from rest at a to full speed at b: in_smooth's integral */
static f32 ik_ramp(f32 a, f32 b, f32 t) {
    if (t <= a) return 0;
    f32 u = in_sat((t - a) / (b - a));
    return (b - a) * (u * u * u - 0.5f * u * u * u * u) + in_max(t - b, 0);
}

/* ---------------------------------------------------------------- the picture */

static u32 *ik_px, *ik_bg;                           /* the frame; a still backdrop, if the candidate wants one */
static f32 *ik_rows, *ik_lo;                         /* a row of light for each band; a layer at half the size */
static int ik_w, ik_h, ik_nb, ik_lw, ik_lh;          /* the picture, its bands; the half-size layer */
static f32 ik_U, ik_iU, ik_cx, ik_cy;                /* an icon unit in pixels, its inverse; the machine's middle */
static f32 ik_fade = 1;                              /* the whole frame, 0 black .. 1 */
static f32 ik_dither[8][8];
static InText ik_made, ik_word;                      /* the words, laid out on the sheet (icon units) */

static void ik_free(void) {
    usize n = (usize)ik_w * ik_h;
    if (ik_px) plat_free(ik_px, n * 4);
    if (ik_bg) plat_free(ik_bg, n * 4);
    if (ik_rows) plat_free(ik_rows, (usize)ik_nb * (ik_w + 2) * 3 * sizeof(f32));
    if (ik_lo) plat_free(ik_lo, (usize)(ik_lw + 2) * (ik_lh + 2) * 3 * sizeof(f32));
    ik_px = ik_bg = 0; ik_rows = ik_lo = 0;
    ik_w = ik_h = 0;
}

static void ik_prepare(int w, int h) {
    static const u8 bayer[64] = {0, 32, 8, 40, 2, 34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26, 12, 44, 4, 36, 14, 46, 6, 38,
                                 60, 28, 52, 20, 62, 30, 54, 22, 3, 35, 11, 43, 1, 33, 9, 41, 51, 19, 59, 27, 49, 17, 57, 25,
                                 15, 47, 7, 39, 13, 45, 5, 37, 63, 31, 55, 23, 61, 29, 53, 21};
    ik_free();
    if (!in_ready) {
        in_tables();
        for (int i = 0; i < 64; i++) ik_dither[i >> 3][i & 7] = (bayer[i] + 0.5f) / 64;
        in_layout(&ik_made, "MADE WITH", 0, 0.022f, 0.07f, 0.02f, 0.506f);
        in_layout(&ik_word, "TOUGH", 0, 0.09f, 0.105f, 0.042f, 0.572f);
    }
    ik_w = w; ik_h = h;
    ik_nb = (h + IK_BAND - 1) / IK_BAND;
    ik_lw = (w + 1) / 2; ik_lh = (h + 1) / 2;
    ik_U = in_min(0.62f * h, 1.05f * w);
    ik_iU = 1 / ik_U;
    ik_cx = w * 0.5f;
    ik_cy = h * 0.5f - 0.12f * ik_U;
    ik_px = plat_alloc((usize)w * h * 4);
    ik_rows = plat_alloc((usize)ik_nb * (w + 2) * 3 * sizeof(f32));
    cand_prepare();
}

/* light to the screen's range: as it is up to 0.8, then rolled off in a smooth shoulder that reaches white at
 * 1.2, so a glow never clips hard. No branch and no division: the compiler does eight pixels at a time. */
static inline f32 ik_tone(f32 v) {
    f32 lo = v < 0.8f ? v : 0.8f, x = v - 0.8f;
    lo = lo < 0 ? 0 : lo;
    x = x < 0 ? 0 : x > 0.4f ? 0.4f : x;
    return lo + x - 1.25f * x * x;
}

static void ik_pack_row(const f32 *row, int y) {
    u32 *out = ik_px + (usize)y * ik_w;
    const f32 *dth = ik_dither[y & 7];               /* dithered: a dark gradient shows no bands */
    int x = 0;
    for (; x + 8 <= ik_w; x += 8)
        for (int j = 0; j < 8; j++) {
            f32 d = dth[j];
            f32 r = ik_tone(row[(x + j) * 3] * ik_fade) * 254.9f + d, g = ik_tone(row[(x + j) * 3 + 1] * ik_fade) * 254.9f + d;
            f32 b = ik_tone(row[(x + j) * 3 + 2] * ik_fade) * 254.9f + d;
            out[x + j] = 0xFF000000u | (u32)(i32)r << 16 | (u32)(i32)g << 8 | (u32)(i32)b;
        }
    for (; x < ik_w; x++) {
        f32 d = dth[x & 7];
        f32 r = ik_tone(row[x * 3] * ik_fade) * 254.9f + d, g = ik_tone(row[x * 3 + 1] * ik_fade) * 254.9f + d;
        f32 b = ik_tone(row[x * 3 + 2] * ik_fade) * 254.9f + d;
        out[x] = 0xFF000000u | (u32)(i32)r << 16 | (u32)(i32)g << 8 | (u32)(i32)b;
    }
}

/* ---------------------------------------------------------------- a still backdrop: deep colour, smoke, sparks
 * engine/intro.c's own, made once for the size; smoke and sparks 0..1 */

typedef struct { InRgb deep, edge; f32 smoke, sparks; } IkBack;

static void ik_bg_band(void *ctx, int bi) {
    const IkBack *b = ctx;
    int y0 = bi * IK_BAND, y1 = y0 + IK_BAND < ik_h ? y0 + IK_BAND : ik_h;
    f32 cell = 0.0162f * ik_U;
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < ik_w; x++) {
            f32 X = (x + 0.5f - ik_cx) * ik_iU, Y = (y + 0.5f - ik_cy) * ik_iU, r = in_len(X, Y);
            InRgb col = in_mix(b->deep, b->edge, audio_exp(0.8f * in_ln(in_sat(r / 0.85f) + 1e-4f)));
            f32 sx = X * 1.3f + 1.9f, sy = Y * 1.3f + 0.58f;
            f32 q1 = in_sin(sx * 2.7f + 1.3f * in_sin(sy * 2.1f + 0.7f));
            f32 q2 = in_sin(sy * 3.9f - 1.1f * q1 + 1.6f * in_sin(sx * 1.7f + 2.2f));
            f32 s1 = 0.5f + 0.5f * in_sin(sx * 1.9f + sy * 1.2f + 1.8f * q2);
            f32 s2 = 0.5f + 0.5f * in_sin(sx * 4.3f - sy * 3.1f + 1.5f * q1 + 0.9f);
            f32 hue = 0.5f + 0.5f * in_sin(sx * 1.1f - sy * 0.8f + 0.5f);
            f32 thick = 0.35f + 0.65f * in_sat(1 - r);
            col = in_add(col, in_mix(IN_VIOLET, IN_CYAN, hue), b->smoke * 0.13f * thick * (0.7f * in_pow(s1, 5) + 0.35f * in_pow(s2, 9)));
            if (b->sparks > 0 && r > 0.15f) {
                f32 gx = (x + 0.5f) / cell, gy = (y + 0.5f) / cell, ha, hb;
                int ix = (int)gx, iy = (int)gy;
                in_hash(ix, iy, &ha, &hb);
                if (ha < 0.3f) {
                    f32 dd = in_len(gx - ix - 0.15f - 0.7f * hb, gy - iy - 0.15f - 0.7f * ha) * cell;
                    f32 k = 0.45f * in_sat(1 - dd / in_max(0.0013f * ik_U, 0.8f)) + 0.12f * in_sq(in_sat(1 - dd / (0.0046f * ik_U)));
                    if (k > 0) col = in_add(col, in_mix(IN_CYAN, IN_WHITE, hb), b->sparks * k * (0.4f + ha / 0.3f * 0.6f));
                }
            }
            f32 d = ik_dither[y & 7][x & 7];
            ik_bg[(usize)y * ik_w + x] = 0xFF000000u | (u32)(in_sat(col.r) * 255 + d) << 16 | (u32)(in_sat(col.g) * 255 + d) << 8 |
                                         (u32)(in_sat(col.b) * 255 + d);
        }
}

static void ik_backdrop(InRgb deep, InRgb edge, f32 smoke, f32 sparks) {
    IkBack b = {deep, edge, smoke, sparks};
    if (!ik_bg) ik_bg = plat_alloc((usize)ik_w * ik_h * 4);
    tough_parallel(ik_bg_band, &b, ik_nb);
}

static void ik_bg_row(f32 *row, int y, f32 k) {      /* the backdrop's row as light, at strength k */
    const u32 *b = ik_bg + (usize)y * ik_w;
    f32 s = k * (1 / 255.0f);
    for (int x = 0; x < ik_w; x++) {
        u32 c = b[x];
        row[x * 3] = (f32)((c >> 16) & 255) * s;
        row[x * 3 + 1] = (f32)((c >> 8) & 255) * s;
        row[x * 3 + 2] = (f32)(c & 255) * s;
    }
}

/* ---------------------------------------------------------------- a layer at half the size
 * For what covers the whole picture and is soft anyway (a tunnel of clouds): made at a quarter of the pixels,
 * (ik_lw + 2) x (ik_lh + 2) with a pixel's border all round, low pixel (i, j) at index (i + 1, j + 1) and its
 * middle at full-size (2 i + 1, 2 j + 1); ik_lo_row lays it into a row twice as large, smoothed. */

static void ik_lo_need(void) {
    if (!ik_lo) ik_lo = plat_alloc((usize)(ik_lw + 2) * (ik_lh + 2) * 3 * sizeof(f32));
}

static void ik_lo_row(f32 *row, int y) {
    int lw3 = (ik_lw + 2) * 3;
    const f32 *a = ik_lo + (usize)((y >> 1) + 1) * lw3, *b = (y & 1) ? a + lw3 : a - lw3;   /* its row, the nearer other */
    for (int i = 0; i < ik_lw; i++) {
        const f32 *pa = a + i * 3, *pb = b + i * 3;  /* the low pixel left of i, then i, then the one after */
        f32 *o = row + i * 6;
        for (int c = 0; c < 3; c++) {
            f32 l = 0.75f * pa[c] + 0.25f * pb[c], m = 0.75f * pa[c + 3] + 0.25f * pb[c + 3], r = 0.75f * pa[c + 6] + 0.25f * pb[c + 6];
            o[c] = 0.75f * m + 0.25f * l;
            o[c + 3] = 0.75f * m + 0.25f * r;        /* a row has a pixel to spare at its end */
        }
    }
}

/* ---------------------------------------------------------------- lines and dots of light
 * A frame's list, made by cand_frame and added to rows by ik_prims_row: a line from a to b (a dot when they are
 * the same) with a core `w` pixels to each side, drawn smooth, and a glow that falls to nothing R pixels out.
 * layer 0 is under the mark, 1 over it. */

typedef struct { f32 x0, y0, dx, dy, il2, w2, i2w, iR2, ext, xmin, xmax, c[3], g[3]; i32 ymin, ymax, layer; } IkPrim;
static IkPrim *ik_prim;
static int ik_nprim, ik_cap_prim;
static i32 *ik_bkt, *ik_items;                       /* each band's prims: where its list starts; the lists */
static int ik_cap_bkt, ik_cap_items;

static void ik_seg(int layer, f32 x0, f32 y0, f32 x1, f32 y1, f32 w, f32 R, InRgb c, f32 core, f32 glow) {
    if (w < 0.5f) { core *= w * 2; w = 0.5f; }       /* thinner than a pixel: fainter instead */
    f32 ext = in_max(R, w + 1);
    f32 xa = in_min(x0, x1) - ext, xb = in_max(x0, x1) + ext, ya = in_min(y0, y1) - ext, yb = in_max(y0, y1) + ext;
    if (!(xb >= 0 && xa < ik_w && yb >= 0 && ya < ik_h) || !(core > 0.003f || glow > 0.003f)) return;
    if (!(xb - xa < 30000 && yb - ya < 30000)) return;   /* a wild one: an end all but behind the eye */
    if (ik_nprim >= ik_cap_prim) {
        int cap = ik_cap_prim ? ik_cap_prim * 2 : 4096;
        IkPrim *n = plat_alloc((usize)cap * sizeof(IkPrim));
        if (ik_prim) {
            mem_copy(n, ik_prim, (usize)ik_nprim * sizeof(IkPrim));
            plat_free(ik_prim, (usize)ik_cap_prim * sizeof(IkPrim));
        }
        ik_prim = n;
        ik_cap_prim = cap;
    }
    IkPrim *p = &ik_prim[ik_nprim++];
    f32 dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    p->x0 = x0; p->y0 = y0; p->dx = dx; p->dy = dy;
    p->il2 = l2 > 1e-6f ? 1 / l2 : 0;
    p->w2 = w * w; p->i2w = 1 / (2 * w);
    p->iR2 = R > 0 ? 1 / (R * R) : 1e9f;
    if (R <= 0) glow = 0;
    p->ext = ext; p->xmin = xa; p->xmax = xb;
    p->ymin = ya < 0 ? 0 : (i32)ya;
    p->ymax = yb >= ik_h ? ik_h - 1 : (i32)yb;
    p->c[0] = c.r * core; p->c[1] = c.g * core; p->c[2] = c.b * core;
    p->g[0] = c.r * glow; p->g[1] = c.g * glow; p->g[2] = c.b * glow;
    p->layer = layer;
}

static void ik_dot(int layer, f32 x, f32 y, f32 w, f32 R, InRgb c, f32 core, f32 glow) { ik_seg(layer, x, y, x, y, w, R, c, core, glow); }

static void ik_bucket(void) {                        /* the frame's list, by band */
    int nb = ik_nb;
    if (ik_cap_bkt < nb + 1) {
        if (ik_bkt) plat_free(ik_bkt, (usize)ik_cap_bkt * 4);
        ik_bkt = plat_alloc((usize)(nb + 1) * 4);
        ik_cap_bkt = nb + 1;
    }
    for (int b = 0; b <= nb; b++) ik_bkt[b] = 0;
    for (int i = 0; i < ik_nprim; i++)
        for (int b = ik_prim[i].ymin / IK_BAND; b <= ik_prim[i].ymax / IK_BAND; b++) ik_bkt[b + 1]++;
    for (int b = 0; b < nb; b++) ik_bkt[b + 1] += ik_bkt[b];
    if (ik_cap_items < ik_bkt[nb]) {
        if (ik_items) plat_free(ik_items, (usize)ik_cap_items * 4);
        ik_cap_items = ik_bkt[nb] * 2 + 1024;
        ik_items = plat_alloc((usize)ik_cap_items * 4);
    }
    for (int i = 0; i < ik_nprim; i++)
        for (int b = ik_prim[i].ymin / IK_BAND; b <= ik_prim[i].ymax / IK_BAND; b++) ik_items[ik_bkt[b]++] = i;
    for (int b = nb; b > 0; b--) ik_bkt[b] = ik_bkt[b - 1];
    ik_bkt[0] = 0;
}

static void ik_prims_row(f32 *row, int y, int layer) {
    int bi = y / IK_BAND;
    for (i32 k = ik_bkt[bi]; k < ik_bkt[bi + 1]; k++) {
        const IkPrim *p = &ik_prim[ik_items[k]];
        if (p->layer != layer || y < p->ymin || y > p->ymax) continue;
        f32 py = y + 0.5f - p->y0, lo = p->xmin, hi = p->xmax;
        if (p->il2 > 0 && in_abs(p->dy) > 0.001f) {   /* the part of the row the line comes near */
            f32 ta = in_sat((py - p->ext) / p->dy), tb = in_sat((py + p->ext) / p->dy);
            f32 xa = p->x0 + p->dx * ta, xb = p->x0 + p->dx * tb;
            lo = in_max(lo, in_min(xa, xb) - p->ext);
            hi = in_min(hi, in_max(xa, xb) + p->ext);
        }
        int x0 = lo < 0 ? 0 : (int)lo, x1 = hi >= ik_w - 1 ? ik_w - 1 : (int)hi;
        f32 dx = p->dx, dy = p->dy, il2 = p->il2, w2 = p->w2, i2w = p->i2w, iR2 = p->iR2;
        f32 cr = p->c[0], cg = p->c[1], cb = p->c[2], gr = p->g[0], gg = p->g[1], gb = p->g[2], ox = 0.5f - p->x0;
        for (int x = x0; x <= x1; x++) {
            f32 px = x + ox, t = (px * dx + py * dy) * il2;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            f32 ex = px - dx * t, ey = py - dy * t, q = ex * ex + ey * ey;
            f32 g = 1 - q * iR2, c = 0.5f + (w2 - q) * i2w;
            g = g < 0 ? 0 : g;
            g *= g;
            c = c < 0 ? 0 : c > 1 ? 1 : c;
            row[x * 3] += cr * c + gr * g;
            row[x * 3 + 1] += cg * c + gg * g;
            row[x * 3 + 2] += cb * c + gb * g;
        }
    }
}

/* ---------------------------------------------------------------- an eye in space
 * The sheet the machine is drawn on is the plane z = 0: x to the right, y down, z towards the one who looks
 * (icon units). An eye, where it looks, how it is rolled; a point of space to the screen; and the sheet as the
 * eye sees it, as a homography (sheet x, y, 1 -> screen x w, y w, w; w is the depth). */

typedef struct { f32 r[3], d[3], f[3], e[3], focal, px, py; } IkCam;   /* right, down, forward; the eye; pixels; the middle */

static void ik_cam(IkCam *c, f32 ex, f32 ey, f32 ez, f32 tx, f32 ty, f32 tz, f32 roll, f32 focal, f32 px, f32 py) {
    f32 fx = tx - ex, fy = ty - ey, fz = tz - ez, il = ik_rsqrt(fx * fx + fy * fy + fz * fz);
    fx *= il; fy *= il; fz *= il;
    f32 rx = -fz, rz = fx, rl = ik_rsqrt(rx * rx + rz * rz);   /* right: up x forward, up being (0, -1, 0) */
    rx *= rl; rz *= rl;
    f32 dx = -rz * fy, dy = rz * fx - rx * fz, dz = rx * fy;   /* down: right x forward */
    f32 cr = in_cos(roll), sr = in_sin(roll);
    c->r[0] = rx * cr + dx * sr; c->r[1] = dy * sr; c->r[2] = rz * cr + dz * sr;
    c->d[0] = dx * cr - rx * sr; c->d[1] = dy * cr; c->d[2] = dz * cr - rz * sr;
    c->f[0] = fx; c->f[1] = fy; c->f[2] = fz;
    c->e[0] = ex; c->e[1] = ey; c->e[2] = ez;
    c->focal = focal; c->px = px; c->py = py;
}

static int ik_proj(const IkCam *c, f32 x, f32 y, f32 z, f32 *sx, f32 *sy, f32 *depth) {   /* 0: behind the eye */
    x -= c->e[0]; y -= c->e[1]; z -= c->e[2];
    f32 w = x * c->f[0] + y * c->f[1] + z * c->f[2];
    if (w < 0.08f) return 0;
    f32 s = c->focal / w;
    *sx = c->px + s * (x * c->r[0] + y * c->r[1] + z * c->r[2]);
    *sy = c->py + s * (x * c->d[0] + y * c->d[1] + z * c->d[2]);
    *depth = w;
    return 1;
}

static void ik_cam_sheet(const IkCam *c, f32 a[9]) {
    f32 t0 = -(c->r[0] * c->e[0] + c->r[1] * c->e[1] + c->r[2] * c->e[2]);
    f32 t1 = -(c->d[0] * c->e[0] + c->d[1] * c->e[1] + c->d[2] * c->e[2]);
    f32 t2 = -(c->f[0] * c->e[0] + c->f[1] * c->e[1] + c->f[2] * c->e[2]);
    a[0] = c->focal * c->r[0] + c->px * c->f[0]; a[1] = c->focal * c->r[1] + c->px * c->f[1]; a[2] = c->focal * t0 + c->px * t2;
    a[3] = c->focal * c->d[0] + c->py * c->f[0]; a[4] = c->focal * c->d[1] + c->py * c->f[1]; a[5] = c->focal * t1 + c->py * t2;
    a[6] = c->f[0]; a[7] = c->f[1]; a[8] = t2;
}

static void ik_inv3(const f32 a[9], f32 o[9]) {      /* in doubles: screen pixels and depths are far apart in size */
    double m[9];
    for (int i = 0; i < 9; i++) m[i] = a[i];
    double c0 = m[4] * m[8] - m[5] * m[7], c1 = m[5] * m[6] - m[3] * m[8], c2 = m[3] * m[7] - m[4] * m[6];
    double det = m[0] * c0 + m[1] * c1 + m[2] * c2, i = det != 0 ? 1 / det : 0;
    o[0] = (f32)(c0 * i); o[1] = (f32)((m[2] * m[7] - m[1] * m[8]) * i); o[2] = (f32)((m[1] * m[5] - m[2] * m[4]) * i);
    o[3] = (f32)(c1 * i); o[4] = (f32)((m[0] * m[8] - m[2] * m[6]) * i); o[5] = (f32)((m[2] * m[3] - m[0] * m[5]) * i);
    o[6] = (f32)(c2 * i); o[7] = (f32)((m[1] * m[6] - m[0] * m[7]) * i); o[8] = (f32)((m[0] * m[4] - m[1] * m[3]) * i);
}

/* ---------------------------------------------------------------- the mark
 * The machine (the fine scale, the toothed ring, the dial, two gears, the cube) and the words, as engine/intro.c
 * draws them - but through a map from the screen to their sheet, so a candidate shows them at any size and from
 * any side; and either solid, or as drawn lines (a drawing of the machine), or one turning into the other from
 * the middle out. The fields are engine/intro.c's InFrame's, with these added. */

typedef struct {
    int on;
    f32 h[9];                                        /* a screen pixel -> the sheet */
    int x0, y0, x1, y1;                              /* its box on the screen */
    f32 fill, line, lw;                              /* solid parts, 0..1; their outlines, 0..1, lw pixels to each side */
    f32 wave;                                        /* solid out to this far from the middle, lines beyond (1e9: all solid) */
    InRgb ink;                                       /* the lines' light */
    f32 light;                                       /* the light in the middle */
    f32 ra, rs, rphi, rsweep;                        /* the ring: there, its size, its angle; how far round it is drawn */
    f32 fine, dial;                                  /* the scales, ticked on round the circle: how far */
    f32 gg[2], gph[2];                               /* the gears: size, angle */
    f32 ca[3], ck[3], cwhite, turn;                  /* the cube's faces: there, how far out; whitened; the top's gear */
    f32 flash, shk, shr;                             /* the lock: a flash, a ring of light going out */
    f32 ma, ta[5], ts[5], tz[5], shine;              /* MADE WITH; TOUGH's letters: there, how far below, their size; the shine */
    f32 wipe, shade;                                 /* the words drawn up to this x only; the backdrop darkened behind them */
} IkMark;

static void ik_mark_turn(IkMark *m, f32 angle) {     /* the ring at this angle, the gears five turns to its one */
    m->rphi = angle;
    for (int i = 0; i < 2; i++) m->gph[i] = in_sat_a[i] - 5 * angle;
}

static void ik_mark_rest(IkMark *m) {                /* all of it there, solid, at rest */
    mem_set(m, 0, sizeof *m);
    m->on = 1; m->fill = 1; m->wave = 1e9f; m->lw = 0.6f;
    m->ink = in_hex(0xD6ECFF);
    m->ra = m->rs = m->rsweep = 1;
    m->fine = m->dial = 1;
    m->gg[0] = m->gg[1] = 1;
    ik_mark_turn(m, 0);
    m->ma = 1; m->wipe = 1e9f; m->shine = -1;
    for (int i = 0; i < 3; i++) m->ca[i] = 1;
    for (int i = 0; i < 5; i++) m->ta[i] = m->tz[i] = 1;
}

static void ik_mark_box(IkMark *m, f32 x0, f32 y0, f32 x1, f32 y1) {
    m->x0 = (int)clamp64((i64)x0 - 1, 0, ik_w); m->x1 = (int)clamp64((i64)x1 + 2, 0, ik_w);
    m->y0 = (int)clamp64((i64)y0 - 1, 0, ik_h); m->y1 = (int)clamp64((i64)y1 + 2, 0, ik_h);
}

/* seen straight on: its middle at (px, py), s pixels to the unit */
static void ik_mark_place(IkMark *m, f32 px, f32 py, f32 s) {
    f32 i = 1 / s, h[9] = {i, 0, -px * i, 0, i, -py * i, 0, 0, 1};
    mem_copy(m->h, h, sizeof h);
    ik_mark_box(m, px - 0.47f * s, py - 0.47f * s, px + 0.47f * s, py + 0.73f * s);
}

/* seen by an eye: a is ik_cam_sheet's */
static void ik_mark_through(IkMark *m, const f32 a[9]) {
    static const f32 corner[4][2] = {{-0.47f, -0.47f}, {0.47f, -0.47f}, {-0.47f, 0.73f}, {0.47f, 0.73f}};
    f32 x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    ik_inv3(a, m->h);
    for (int i = 0; i < 4; i++) {
        f32 X = corner[i][0], Y = corner[i][1], w = a[6] * X + a[7] * Y + a[8];
        if (w < 0.05f) { x0 = y0 = 0; x1 = (f32)ik_w; y1 = (f32)ik_h; break; }   /* a corner behind the eye: anywhere */
        f32 sx = (a[0] * X + a[1] * Y + a[2]) / w, sy = (a[3] * X + a[4] * Y + a[5]) / w;
        x0 = in_min(x0, sx); x1 = in_max(x1, sx); y0 = in_min(y0, sy); y1 = in_max(y1, sy);
    }
    ik_mark_box(m, in_max(x0, -8), in_max(y0, -8), in_min(x1, ik_w + 8), in_min(y1, ik_h + 8));
}

typedef struct { f32 solid, drawn, lw, aa, iaa; InRgb ink; } IkPen;   /* how a part is put down at a pixel; the pixel's size on the sheet */

/* a thin part (a tick, a hairline) d away (sheet units; inside it below 0): drawn, it is a stroke of the pen */
static inline InRgb ik_thin(const IkPen *p, InRgb col, f32 d, InRgb c, f32 alpha) {
    f32 a = in_sat(0.5f - d * p->iaa) * alpha;
    if (a <= 0) return col;
    if (p->solid > 0) col = in_mix(col, c, a * p->solid);
    if (p->drawn > 0) col = in_add(col, p->ink, 0.85f * a * p->drawn);
    return col;
}

/* the machine over a pixel that looks at (X, Y) of the sheet, r from its middle */
static InRgb ik_machine(const IkMark *m, const IkPen *p, InRgb col, f32 X, f32 Y, f32 r) {
    f32 iaa = p->iaa;

    if (m->light > 0 && r < 0.36f) {                 /* the light: the blue round the middle, the bright centre */
        f32 g = 1 - r * (1 / 0.36f), c = in_sat(1 - r * 5);
        col = in_add(col, IN_GLOW, 0.6f * g * g * ik_sqrt(g) * m->light);
        col = in_add(col, IN_CORE, 0.4f * c * c * m->light);
    }

    if (r > 0.244f && r < 0.47f) {                   /* what goes round the middle wants the angle: only where it is */
        f32 rr = r / m->rs;
        int fine = m->fine > 0 && r < 0.272f, dial = m->dial > 0 && r > 0.335f && r < 0.39f;
        int ring = m->ra > 0 && rr > IN_RING_IN - 0.01f && rr < IN_RING_PITCH + IN_RING_H;
        f32 th = fine || dial || ring ? ik_atan2t(Y, X) * IN_TAU : 0;

        if (fine) {                                  /* the fine scale: 120 marks, longer every 10, ticked on against the clock */
            f32 step = IN_TAU / 120, k = in_round(th * (120 / IN_TAU)), a = th - k * step;
            f32 at = 0.75f - k * (1 / 120.0f);
            at -= in_floor(at);
            if (at <= m->fine) {
                f32 inner = ((i64)k % 10 == 0) ? 0.247f : 0.255f;
                col = ik_thin(p, col, in_max(in_max(in_abs(r * in_sin(a)) - 0.0011f, inner - r), r - 0.265f), IN_STEEL, 0.9f);
            }
            at = 0.75f - th * (1 / IN_TAU);
            at -= in_floor(at);
            if (at <= m->fine) col = ik_thin(p, col, in_abs(r - 0.2665f) - 0.0012f, IN_STEEL, 1);
        }

        if (ring) {                                  /* the toothed ring, its lightening holes, a turned groove */
            f32 at = th * (1 / IN_TAU) + 0.25f;
            at -= in_floor(at);
            if (at <= m->rsweep) {
                f32 ta = th - m->rphi, iar = iaa * m->rs;
                f32 d = in_max(in_min(rr - IN_RING_ROOT, in_teeth(rr, ta, 60, IN_RING_ROOT - 0.004f, IN_RING_PITCH + IN_RING_H * 0.5f, 0, 0.5f)),
                               IN_RING_IN - rr);
                f32 hs = IN_TAU / 12, ha = ta - hs / 2;
                ha -= in_round(ha * (12 / IN_TAU)) * hs;
                d = in_max(d, -(in_len(rr * in_cos(ha) - 0.305f, rr * in_sin(ha)) - 0.0078f));
                f32 a = in_sat(0.5f - d * iar) * m->ra * p->solid;
                if (a > 0) {
                    InRgb c = in_brass(th, in_sat((rr - IN_RING_IN) * (1 / (IN_RING_PITCH + IN_RING_H * 0.5f - IN_RING_IN))));
                    c = in_mix(c, IN_BRASS_HI, 0.5f * in_sat(1 + d * 400) * in_sat(0.5f + 0.5f * in_cos(th + 2.356f)));   /* bevel */
                    col = in_mix(col, c, a);
                    col = in_mix(col, IN_BRASS_D, in_sat(0.5f - (in_abs(rr - 0.2985f) - 0.0009f) * iar) * 0.6f * m->ra * p->solid);
                }
                if (p->drawn > 0) col = in_add(col, p->ink, in_sat(0.5f + p->lw - in_abs(d) * iar) * m->ra * p->drawn);
            }
        }

        if (dial) {                                  /* the dial: 60 marks, longer every 5, and its thin ring; the newest shines */
            f32 step = IN_TAU / 60, k = in_round(th * (60 / IN_TAU)), a = th - k * step;
            f32 at = k * (1 / 60.0f) + 0.25f;
            at -= in_floor(at);
            if (at <= m->dial) {
                int major = (i64)k % 5 == 0;
                f32 d = in_max(in_max(in_abs(r * in_sin(a)) - (major ? 0.0024f : 0.0013f), (major ? 0.343f : 0.354f) - r), r - 0.369f);
                f32 fresh = m->dial < 1 ? in_sat(1 - (m->dial - at) / 0.06f) : 0;
                if (d < p->aa) col = ik_thin(p, col, d, in_mix(in_brass(th, 0.5f), IN_WHITE, 0.8f * fresh), 1);
            }
            at = th * (1 / IN_TAU) + 0.25f;
            at -= in_floor(at);
            if (at <= m->dial && in_abs(r - 0.3765f) < 0.0035f + p->aa) {
                f32 fresh = m->dial < 1 ? in_sat(1 - (m->dial - at) / 0.06f) : 0;
                col = ik_thin(p, col, in_max(in_abs(r - 0.3765f) - 0.0035f, 0),
                              in_mix(in_brass(th, in_sat((r - 0.373f) * (1 / 0.007f))), IN_WHITE, 0.8f * fresh), 1);
            }
        }

        for (int i = 0; i < 2; i++) {                /* the two gears */
            f32 g = m->gg[i], dx = X - in_sat_x[i], dy = Y - in_sat_y[i];
            if (g < 0.02f || dx * dx + dy * dy > 0.0064f * g * g) continue;
            f32 lx = dx / g, ly = dy / g;
            f32 d = in_gear(lx, ly, 12, IN_SAT_PITCH, IN_RING_H, m->gph[i], 0.011f, 0.024f, 0.045f, 5);
            f32 a = in_sat(0.5f - d * g * iaa) * p->solid;
            if (a > 0) {
                f32 lt = ik_atan2t(ly, lx) * IN_TAU, lr = in_len(lx, ly);
                InRgb c = in_brass(lt, in_sat(lr * (1 / (IN_SAT_PITCH + IN_RING_H * 0.5f))));
                c = in_mix(c, IN_BRASS_HI, 0.5f * in_sat(1 + d * (1 / 0.0022f)) * in_sat(0.5f + 0.5f * in_cos(lt + 2.356f)));
                col = in_mix(col, c, a);
                col = in_ink(col, in_abs(lr - 0.017f) - 0.0008f, IN_BRASS_D, p->aa / g, 0.7f * a);
            }
            if (p->drawn > 0) col = in_add(col, p->ink, in_sat(0.5f + p->lw - in_abs(d) * g * iaa) * p->drawn);
        }
    }

    /* the lock: light from behind the cube, and a ring of it going out */
    if (m->flash > 0.003f) col = in_add(col, IN_CORE, 0.8f * m->flash * in_sq(in_sat(1 - r * (1 / 0.55f))));
    if (m->shk > 0.003f) col = in_add(col, IN_CORE, 0.5f * m->shk * in_sq(in_sat(1 - in_abs(r - m->shr) * (1 / 0.03f))));

    /* the cube: three faces */
    for (int i = 0; i < 3 && r < 0.58f; i++) {
        const InFace *c = &in_face[i];
        if (m->ca[i] <= 0) continue;
        f32 fx = X - c->dx * m->ck[i], fy = Y - c->dy * m->ck[i];
        if (in_abs(fx) > IN_CUBE || in_abs(fy) > IN_CUBE + 0.01f) continue;
        f32 out = -1e9f, dm = 1;                     /* how far outside its straight edges: never more than its distance */
        for (int e = 0; e < c->shape.n; e++) out = in_max(out, c->shape.nx[e] * fx + c->shape.ny[e] * fy - c->shape.c[e]);
        if (out - c->shape.r > (1.5f + p->lw) * p->aa) continue;
        f32 d = in_poly_dist(&c->shape, fx, fy), a = in_sat(0.5f - d * iaa) * m->ca[i];
        if (a > 0) {
            f32 ua = c->inv[0] * (fx - c->ox) + c->inv[1] * (fy - c->oy), ub = c->inv[2] * (fx - c->ox) + c->inv[3] * (fy - c->oy);
            if (ua > -0.05f && ua < 1.05f && ub > -0.05f && ub < 1.05f) dm = in_mark(i, ua, ub, m->turn) * c->scale;
        }
        if (a > 0 && p->solid > 0) {
            InRgb k = in_mix(c->ca, c->cb, in_sat((fy + IN_CUBE) * (0.5f / IN_CUBE)));
            k = in_mix(k, IN_WHITE, 0.35f * in_sat(1 + d * 250));        /* a polished edge */
            f32 mk = in_sat(0.5f - dm * iaa);
            if (mk > 0) k = in_mix(k, i ? IN_WHITE : IN_MARK, 0.97f * mk);
            col = in_mix(col, in_mix(k, IN_WHITE, m->cwhite), a * p->solid);
        }
        if (p->drawn > 0) {
            f32 l = in_max(in_sat(0.5f + p->lw - in_abs(d) * iaa), a > 0 ? 0.8f * in_sat(0.5f + p->lw - in_abs(dm) * iaa) : 0);
            col = in_add(col, p->ink, l * m->ca[i] * p->drawn);
        }
    }
    return col;
}

/* MADE WITH, small and in steel between two brass lines; TOUGH in brass, a shine crossing it */
static InRgb ik_letters(const IkMark *m, const IkPen *p, InRgb col, f32 X, f32 Y) {
    f32 rev = in_sat((m->wipe - X) * (1 / 0.012f)), aa = p->aa, iaa = p->iaa;
    if (rev <= 0) return col;
    if (m->ma > 0 && Y < 0.54f) {
        const InText *t = &ik_made;
        if (Y > t->top - 2 * aa && Y < t->top + t->cap + 2 * aa) {
            f32 ic = 1 / t->cap;
            for (int i = 0; i < t->n; i++) {
                if (t->s[i] == ' ' || X < t->x[i] - 2 * aa || X > t->x[i] + t->w[i] + 2 * aa) continue;
                f32 d = in_glyph(t->s[i], (X - t->x[i]) * ic, (Y - t->top) * ic, t->hw) * t->cap;
                col = ik_thin(p, col, d, IN_STEEL, 0.95f * m->ma * rev);
            }
            f32 gap = 0.03f, len = 0.1f * m->ma, thick = in_max(0.0016f, 0.6f * aa), my = t->top + t->cap / 2;
            for (int s = -1; s <= 1; s += 2) {       /* the lines, growing outwards */
                f32 mx = s < 0 ? t->left - gap - len / 2 : t->right + gap + len / 2;
                col = ik_thin(p, col, in_round_rect(X - mx, Y - my, len / 2, thick, thick), IN_BRASS_L, m->ma * rev);
            }
        }
        return col;
    }
    const InText *t = &ik_word;
    for (int i = 0; i < t->n; i++) {
        f32 hw = t->w[i] / 2, lx = X - t->x[i] - hw;                     /* from the letter's own middle */
        if (m->ta[i] <= 0 || in_abs(lx) > hw + 2 * aa) continue;
        f32 z = m->tz[i], ic = 1 / t->cap;
        lx /= z;                                                         /* at its size */
        f32 v = ((Y - t->top - t->cap / 2) / z + t->cap / 2) * ic - m->ts[i];
        if (v < -0.05f || v > 1.05f) continue;
        f32 d = in_glyph(t->s[i], (lx + hw) * ic, v, t->hw) * t->cap * z;
        f32 a = in_sat(0.5f - d * iaa) * m->ta[i] * p->solid * rev;
        if (a > 0) {
            InRgb c = in_mix(IN_BRASS_HI, IN_BRASS_L, in_sat(v * 1.25f));
            c = in_mix(c, IN_BRASS_D, 0.4f * in_sat((v - 0.55f) * (1 / 0.45f)));
            c = in_mix(c, IN_WHITE, 0.3f * in_sat(1 + d / (0.035f * t->cap)) * in_sat(1 - v * 1.6f));   /* a lit edge */
            f32 sx = t->left - 0.12f + (t->right - t->left + 0.24f) * m->shine + (v - 0.5f) * t->cap * -0.6f;
            if (in_abs(X - sx) < 0.14f) c = in_mix(c, IN_WHITE, 0.9f * audio_exp(-in_sq((X - sx) * (1 / 0.045f))));
            col = in_mix(col, c, a);
        }
        if (p->drawn > 0) col = in_add(col, p->ink, in_sat(0.5f + p->lw - in_abs(d) * iaa) * m->ta[i] * p->drawn * rev);
    }
    return col;
}

static void ik_mark_row(const IkMark *m, f32 *row, int y) {
    if (!m->on || y < m->y0 || y >= m->y1) return;
    const f32 *h = m->h;
    f32 sy = y + 0.5f, r0 = 1e9f, r1 = 0;            /* nearest and farthest from the middle that anything of the machine is */
    for (int i = 0; i < 3; i++)
        if (m->ca[i] > 0) { r0 = 0; r1 = in_max(r1, 0.23f + m->ck[i]); }
    if (m->light > 0) { r0 = 0; r1 = in_max(r1, 0.36f); }
    if (m->flash > 0.003f) { r0 = 0; r1 = 1; }
    if (m->shk > 0.003f) { r0 = in_min(r0, m->shr - 0.03f); r1 = in_max(r1, m->shr + 0.03f); }
    if (m->fine > 0) { r0 = in_min(r0, 0.244f); r1 = in_max(r1, 0.272f); }
    if (m->ra > 0) { r0 = in_min(r0, 0.28f * m->rs); r1 = in_max(r1, 0.347f * m->rs); }
    if (m->dial > 0) { r0 = in_min(r0, 0.335f); r1 = in_max(r1, 0.39f); }
    for (int i = 0; i < 2; i++)
        if (m->gg[i] >= 0.02f) { r0 = in_min(r0, 0.39f - 0.08f * m->gg[i]); r1 = in_max(r1, 0.395f + 0.08f * m->gg[i]); }
    f32 r0s = r0 > 0 ? r0 * r0 : 0, r1s = r1 * r1;
    int words = m->ma > 0 || m->ta[0] > 0 || m->ta[1] > 0 || m->ta[2] > 0 || m->ta[3] > 0 || m->ta[4] > 0;
    int flat = h[1] == 0 && h[3] == 0 && h[6] == 0 && h[7] == 0;   /* seen straight on: no division, a pixel the same size all over */
    int x0 = m->x0, x1 = m->x1;
    f32 iw = 1, aa = 1, iaa = 1, Y = 0;
    if (flat) {                                      /* and the part of the row there is anything in */
        iw = 1 / h[8];
        Y = (h[4] * sy + h[5]) * iw;
        aa = in_max(in_abs(h[0]), in_abs(h[4])) * iw;
        iaa = 1 / aa;
        f32 half = 0.47f;
        if (Y < 0.47f) {
            if (r1s <= Y * Y) return;
            half = in_min(half, ik_sqrt(r1s - Y * Y));
        } else {
            int in_words = words && Y > 0.5f && Y < 0.705f && !(Y > 0.535f && Y < 0.565f);
            if (!in_words && m->shade <= 0) return;
            if (m->shade <= 0) half = 0.31f;
        }
        f32 mid = -h[2] / h[0], span = half / (h[0] * iw);
        x0 = (int)clamp64((i64)(mid - span) - 1, m->x0, m->x1);
        x1 = (int)clamp64((i64)(mid + span) + 2, m->x0, m->x1);
    }
    for (int x = x0; x < x1; x++) {
        f32 sx = x + 0.5f, X;
        if (flat) X = (h[0] * sx + h[2]) * iw;
        else {
            f32 w = h[6] * sx + h[7] * sy + h[8];
            if (w <= 1e-6f) continue;
            iw = 1 / w;
            X = (h[0] * sx + h[1] * sy + h[2]) * iw;
            Y = (h[3] * sx + h[4] * sy + h[5]) * iw;
        }
        if (in_abs(X) > 0.47f || Y < -0.47f || Y > 0.73f) continue;
        f32 r2 = X * X + Y * Y;
        int mach = Y < 0.47f, text = Y > 0.49f;
        if (mach ? r2 < r0s || r2 > r1s : !text || (!words && m->shade <= 0)) continue;
        if (!flat) {
            aa = in_max(in_abs(h[0] - X * h[6]) + in_abs(h[1] - X * h[7]), in_abs(h[3] - Y * h[6]) + in_abs(h[4] - Y * h[7])) * iw;
            iaa = 1 / aa;
        }
        f32 r = ik_sqrt(r2), wk = m->wave > 1e8f ? 1 : in_sat((m->wave - r) * 20);
        IkPen pen = {m->fill * wk, m->line * (1 - wk), m->lw, aa, iaa, m->ink};
        InRgb col = {row[x * 3], row[x * 3 + 1], row[x * 3 + 2]};
        if (mach) col = ik_machine(m, &pen, col, X, Y, r);
        else {
            if (m->shade > 0) {
                f32 k = 1 - m->shade * in_sat((0.45f - in_abs(X)) * 10) * in_sat((Y - 0.49f) * 20) * in_sat((0.73f - Y) * 20);
                col.r *= k; col.g *= k; col.b *= k;
            }
            if (words && in_abs(X) < 0.31f && Y > 0.5f && Y < 0.705f) col = ik_letters(m, &pen, col, X, Y);
        }
        row[x * 3] = col.r; row[x * 3 + 1] = col.g; row[x * 3 + 2] = col.b;
    }
}

/* ---------------------------------------------------------------- a frame */

static void ik_band(void *ctx, int bi) {
    (void)ctx;
    int y0 = bi * IK_BAND, y1 = y0 + IK_BAND < ik_h ? y0 + IK_BAND : ik_h;
    f32 *row = ik_rows + (usize)bi * (ik_w + 2) * 3;
    for (int y = y0; y < y1; y++) {
        cand_row(row, y);
        ik_pack_row(row, y);
    }
}

static void ik_render(f32 t) {                       /* the picture t seconds in, into ik_px */
    ik_nprim = 0;
    ik_fade = 1;
    cand_frame(t);
    ik_bucket();
    tough_parallel(ik_band, 0, ik_nb);
}

/* a bell: sines at the given pitches, each ringing out in its own time; laid into s at `at` */
static void ik_bell(Sound *s, f32 at, const f32 (*part)[3], int n, f32 len, f32 echo, f32 vol) {
    Sound *b = sound_new(len);
    for (int i = 0; i < n; i++) {
        Sound *p = sound_new(len);
        synth_tone(p, 0, 0, part[i][0], part[i][0], WAVE_SINE, part[i][1]);
        synth_adsr(p, 0.004f, 0, 1, 0.3f);
        synth_decay(p, 0, part[i][2]);
        synth_add(b, p, 0, 1);
        sound_free(p);
    }
    if (echo > 0) synth_echo(b, echo, 0.28f);
    synth_add(s, b, at, vol);
    sound_free(b);
}

/* a soft thump: a sine falling from f0 to f1 */
static void ik_thump(Sound *s, f32 at, f32 f0, f32 f1, f32 vol) {
    Sound *p = sound_new(0.5f);
    synth_tone(p, 0, 0, f0, f1, WAVE_SINE, 1);
    synth_adsr(p, 0.003f, 0, 1, 0.05f);
    synth_decay(p, 0, 0.1f);
    synth_add(s, p, at, vol);
    sound_free(p);
}

/* noise through a band, swelling over `rise` seconds and gone `fall` after: air, a whoosh */
static void ik_air(Sound *s, f32 at, f32 rise, f32 fall, f32 freq, f32 q, int sharp, f32 vol) {
    Sound *p = sound_new(rise + fall + 0.02f);
    synth_tone(p, 0, 0, 0, 0, WAVE_NOISE, 1);
    if (freq > 0) synth_bandpass(p, freq, q);
    else synth_highpass(p, -freq, q);
    for (int i = 0; i <= sharp; i++) synth_adsr(p, rise, fall, 0, 0.01f);
    synth_add(s, p, at, vol);
    sound_free(p);
}

#endif
