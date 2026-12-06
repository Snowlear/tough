/* Tough's intro: three seconds shown before every game made with the engine (tough_run plays it before the
 * game's init). Not a film: every frame is drawn here, from shapes, at the window's own size - the machine of
 * tools/launcher/DESIGN.md coming to life. A light is struck and a vortex opens; the brass ring spins in and
 * settles, its dial ticked on mark by mark; two gears drop in and turn with it, tooth for tooth; the cube's
 * three faces fly together and lock with a flash; MADE WITH TOUGH; and out to black.
 *
 *   intro_start()     once
 *   intro_update()    every update step; 0 once it is over (its memory given back)
 *   intro_draw()      every frame while it plays
 *
 * Its sound is the game's choice: tough_intro_sound = 0 before tough_run, and it plays silent.
 *
 * How: the picture is made on the CPU, on every core, and shown with gfx_blit, so the GPU and the CPU
 * renderer show the same thing. What never moves (the deep blue, the smoke, the sparks) is drawn once;
 * each pixel near the machine keeps its angle and its distance from the middle, so a frame is table
 * look-ups for the vortex and distances to shapes only where the brass, the cube and the letters are. */
#include "tough.h"

int tough_intro = 1, tough_intro_sound = 1;

#define IN_STEPS 180                                 /* three seconds of update steps */
#define IN_TAU 6.28318531f
#define IN_RMAX 0.8f                                 /* the machine's reach, in icon units, from its middle */
#define IN_BAND 16                                   /* rows a core takes at a time */
#define IN_LOCK 1.42f                                /* the moment the cube's faces meet */

typedef struct { f32 r, g, b; } InRgb;

static InRgb in_hex(u32 v) { InRgb c = {((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f}; return c; }
static InRgb in_mix(InRgb a, InRgb b, f32 t) { InRgb c = {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; return c; }
static InRgb in_add(InRgb a, InRgb l, f32 k) { InRgb c = {a.r + l.r * k, a.g + l.g * k, a.b + l.b * k}; return c; }
static f32 in_sat(f32 v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static f32 in_min(f32 a, f32 b) { return a < b ? a : b; }
static f32 in_max(f32 a, f32 b) { return a > b ? a : b; }
static f32 in_abs(f32 a) { return a < 0 ? -a : a; }
static f32 in_sq(f32 a) { return a * a; }
static f32 in_sin(f32 x) { return audio_sin(x); }
static f32 in_cos(f32 x) { return audio_sin(x + 1.57079633f); }
static f32 in_len(f32 x, f32 y) { return tough_sqrtf(x * x + y * y); }
static f32 in_round(f32 v) { return (f32)(i64)(v < 0 ? v - 0.5f : v + 0.5f); }
static f32 in_floor(f32 v) { f32 t = (f32)(i64)v; return t > v ? t - 1 : t; }
static f32 in_angle(f32 y, f32 x) { return (f32)fatan2_fine((i64)(y * 1048576), (i64)(x * 1048576)) * (IN_TAU / 262144); }

static f32 in_ln(f32 x) {                            /* natural log: the exponent, and a series for the rest */
    union { f32 f; u32 i; } v = {x};
    f32 e = (f32)(i32)((v.i >> 23) & 255) - 127;
    v.i = (v.i & 0x7FFFFF) | 0x3F800000;             /* the mantissa, 1..2 */
    f32 z = (v.f - 1) / (v.f + 1), z2 = z * z;
    return e * 0.69314718f + 2 * z * (1 + z2 * (0.33333333f + z2 * (0.2f + z2 * (0.14285714f + z2 * 0.11111111f))));
}

static f32 in_pow(f32 v, int n) {
    f32 r = 1;
    for (; n; n >>= 1, v *= v)
        if (n & 1) r *= v;
    return r;
}

/* the ways a part arrives: smoothly between two moments; fast, then settling; past its place and back */
static f32 in_smooth(f32 a, f32 b, f32 t) { t = in_sat((t - a) / (b - a)); return t * t * (3 - 2 * t); }
static f32 in_out3(f32 x) { x = 1 - in_sat(x); return 1 - x * x * x; }
static f32 in_back(f32 x) { x = in_sat(x) - 1; return 1 + 2.70158f * x * x * x + 1.70158f * x * x; }

static InRgb in_ink(InRgb col, f32 d, InRgb color, f32 aa, f32 alpha) {
    f32 a = in_sat(0.5f - d / aa) * alpha;
    return a > 0 ? in_mix(col, color, a) : col;
}

/* ---------------------------------------------------------------- shapes, as distances (the icon's) */

static f32 in_round_rect(f32 x, f32 y, f32 hw, f32 hh, f32 r) {
    f32 qx = in_abs(x) - hw + r, qy = in_abs(y) - hh + r;
    return in_len(in_max(qx, 0), in_max(qy, 0)) + in_min(in_max(qx, qy), 0) - r;
}

static f32 in_seg(f32 x, f32 y, f32 ax, f32 ay, f32 bx, f32 by) {   /* to the line from a to b */
    f32 ex = bx - ax, ey = by - ay;
    f32 t = in_sat(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey));
    return in_len(x - ax - ex * t, y - ay - ey * t);
}

/* gear teeth round a circle: n of them from root out to tip, the first at angle phase, a little tapered;
 * fill: how much of each pitch a tooth takes at its middle */
static f32 in_teeth(f32 r, f32 th, int n, f32 root, f32 tip, f32 phase, f32 fill) {
    f32 step = IN_TAU / n, a = th - phase;
    a -= in_round(a / step) * step;
    f32 tx = r * in_cos(a), ty = r * in_sin(a), mid = (root + tip) / 2, half = (tip - root) / 2;
    f32 w = step * mid * fill * 0.5f * (1.15f - 0.3f * in_sat((tx - root) / (tip - root)));
    return in_round_rect(tx - mid, ty, half, w, in_min(w, half) * 0.35f);
}

/* a whole gear: n teeth on pitch radius rp, h tall; a hole, a hub, a rim, spokes */
static f32 in_gear(f32 lx, f32 ly, int n, f32 rp, f32 h, f32 phase, f32 hole, f32 hub, f32 rim, int spokes) {
    f32 r = in_len(lx, ly), th = in_angle(ly, lx);
    f32 d = in_min(r - (rp - h * 0.5f), in_teeth(r, th, n, rp - h * 0.6f, rp + h * 0.5f, phase, 0.5f));
    d = in_max(d, hole - r);
    f32 step = IN_TAU / spokes, a = th - phase - step / 2;
    a -= in_round(a / step) * step;
    f32 spoke = in_abs(r * in_sin(a)) - 0.0055f;
    return in_max(d, -in_max(in_max(hub - r, r - rim), -spoke));
}

/* a convex shape of up to 4 corners, its edges moved in by `inset`, its corners rounded by r */
typedef struct { int n; f32 nx[4], ny[4], c[4], px[4], py[4], r; } InPoly;

static void in_poly(InPoly *p, const f32 *xy, int n, f32 inset, f32 r) {
    f32 q[8], area = 0;
    for (int i = 0; i < n; i++) {
        int k = (i + 1) % n;
        area += xy[i * 2] * xy[k * 2 + 1] - xy[k * 2] * xy[i * 2 + 1];
    }
    for (int i = 0; i < n; i++) {                    /* one way round, whichever way they were given */
        int s = area < 0 ? n - 1 - i : i;
        q[i * 2] = xy[s * 2];
        q[i * 2 + 1] = xy[s * 2 + 1];
    }
    for (int i = 0; i < n; i++) {
        int k = (i + 1) % n;
        f32 dx = q[k * 2] - q[i * 2], dy = q[k * 2 + 1] - q[i * 2 + 1], l = in_len(dx, dy);
        p->nx[i] = dy / l;
        p->ny[i] = -dx / l;
        p->c[i] = p->nx[i] * q[i * 2] + p->ny[i] * q[i * 2 + 1] - inset - r;
    }
    for (int i = 0; i < n; i++) {
        int a = (i + n - 1) % n;
        f32 det = p->nx[a] * p->ny[i] - p->ny[a] * p->nx[i];
        p->px[i] = (p->c[a] * p->ny[i] - p->ny[a] * p->c[i]) / det;
        p->py[i] = (p->nx[a] * p->c[i] - p->c[a] * p->nx[i]) / det;
    }
    p->n = n;
    p->r = r;
}

static f32 in_poly_dist(const InPoly *p, f32 x, f32 y) {
    f32 inside = -1e9f;
    for (int i = 0; i < p->n; i++) inside = in_max(inside, p->nx[i] * x + p->ny[i] * y - p->c[i]);
    if (inside <= 0) return inside - p->r;
    f32 best = 1e9f;
    for (int i = 0; i < p->n; i++) {
        int k = (i + 1) % p->n;
        best = in_min(best, in_seg(x, y, p->px[i], p->py[i], p->px[k], p->py[k]));
    }
    return best - p->r;
}

/* ---------------------------------------------------------------- the letters
 * Our own, for the eleven the intro writes, and made the way the machine is: capitals milled from plate. One
 * weight, every end cut square, and where another hand would draw a curve, a corner cut off at 45 degrees -
 * the cube's own angles. Bars and stems are boxes, bowls are rings with cut corners, slanted strokes end flat
 * on the lines the letters stand between. In a box 1 tall (y down) and as wide as in_glyph_w says; h is half
 * the stroke, c how much of a corner is cut. in_glyph is the distance to the letter. */

static f32 in_glyph_w(char c, f32 h) {
    switch (c) {
    case 'T': return 0.82f;
    case 'O': case 'G': return 0.9f;
    case 'U': case 'H': case 'D': return 0.86f;
    case 'A': return 0.88f;
    case 'M': return 1.06f;
    case 'E': return 0.72f;
    case 'W': return 1.3f;
    case 'I': return 2 * h;
    }
    return 0.55f;                                    /* a space */
}

static f32 in_box(f32 x, f32 y, f32 x0, f32 y0, f32 x1, f32 y1) {
    return in_round_rect(x - (x0 + x1) / 2, y - (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, 0);
}

/* a box round the origin with its corners cut by c */
static f32 in_cut(f32 x, f32 y, f32 hw, f32 hh, f32 c) {
    f32 qx = in_abs(x) - hw, qy = in_abs(y) - hh;
    return in_max(in_max(qx, qy), (qx + qy + c) * 0.70710678f);
}

/* a ring of it, s thick all the way round: the inner corners are cut less, so the slanted parts weigh the same */
static f32 in_cut_ring(f32 x, f32 y, f32 hw, f32 hh, f32 c, f32 s) {
    return in_max(in_cut(x, y, hw, hh, c), -in_cut(x, y, hw - s, hh - s, in_max(c - 0.5858f * s, 0)));
}

/* a slanted stroke through a and b, h each side, kept between the letter's top and bottom and from x0 to x1 */
static f32 in_slant(f32 x, f32 y, f32 ax, f32 ay, f32 bx, f32 by, f32 h, f32 x0, f32 x1) {
    f32 ex = bx - ax, ey = by - ay;
    f32 d = in_abs((x - ax) * ey - (y - ay) * ex) / in_len(ex, ey) - h;
    return in_max(in_max(d, in_max(-y, y - 1)), in_max(x0 - x, x - x1));
}

static f32 in_glyph(char ch, f32 x, f32 y, f32 h) {
    f32 w = in_glyph_w(ch, h), s = 2 * h, m = w / 2, d = 1e9f;
    f32 c = 0.27f, k = h * 1.12f;                    /* k: a slanted stroke's half width along the line it stands on */
    switch (ch) {
    case 'T':
        return in_min(in_box(x, y, 0, 0, w, s), in_box(x, y, m - h, 0, m + h, 1));
    case 'H':
        d = in_min(in_box(x, y, 0, 0, s, 1), in_box(x, y, w - s, 0, w, 1));
        return in_min(d, in_box(x, y, 0, 0.5f - h, w, 0.5f + h));
    case 'I':
        return in_box(x, y, 0, 0, s, 1);
    case 'E':
        d = in_min(in_box(x, y, 0, 0, s, 1), in_box(x, y, 0, 0, w, s));
        d = in_min(d, in_box(x, y, 0, 0.5f - h, w - 0.1f, 0.5f + h));
        return in_min(d, in_box(x, y, 0, 1 - s, w, 1));
    case 'M':
        d = in_min(in_box(x, y, 0, 0, s, 1), in_box(x, y, w - s, 0, w, 1));
        d = in_min(d, in_max(in_slant(x, y, k, 0, m, 0.8f, h, 0, m), y - 0.8f - k));
        return in_min(d, in_max(in_slant(x, y, w - k, 0, m, 0.8f, h, m, w), y - 0.8f - k));
    case 'W': {
        f32 a = 0.285f * w, b = 0.715f * w;
        d = in_min(in_slant(x, y, k, 0, a, 1, h, 0, a), in_slant(x, y, a, 1, m, 0, h, a, m));
        d = in_min(d, in_slant(x, y, m, 0, b, 1, h, m, b));
        return in_min(d, in_slant(x, y, b, 1, w - k, 0, h, b, w));
    }
    case 'A':                                        /* two stems under a cut top, a bar between them */
        d = in_max(in_cut_ring(x - m, y - 1, m, 1, c, s), y - 1);
        return in_min(d, in_box(x, y, h, 0.58f, w - h, 0.58f + 0.85f * s));
    case 'D':                                        /* a stem, and a bowl that runs straight into it */
        d = in_max(in_cut_ring(x - (w - 1), y - 0.5f, 1, 0.5f, c, s), -x);
        return in_min(d, in_box(x, y, 0, 0, s, 1));
    case 'U':                                        /* two stems over a cut foot */
        return in_max(in_cut_ring(x - m, y, m, 1, c, s), -y);
    case 'O':
        return in_cut_ring(x - m, y - 0.5f, m, 0.5f, c, s);
    case 'G': {                                      /* an O opened at the right, a bar to its middle */
        f32 top = 0.5f - h + 0.05f;
        d = in_max(in_cut_ring(x - m, y - 0.5f, m, 0.5f, c, s), -in_box(x, y, m, 0.5f - h - 0.16f, w + 1, top));
        return in_min(d, in_box(x, y, m - 0.02f, top, w, top + s));
    }
    }
    return d;
}

/* a line of them, laid out round the picture's middle; sizes in pixels */
typedef struct { const char *s; int n; f32 cap, hw, top, left, right, x[12], w[12]; } InText;

static void in_layout(InText *t, const char *s, f32 mid, f32 cap, f32 hw, f32 track, f32 top) {
    f32 x = 0;
    t->s = s; t->cap = cap; t->hw = hw; t->top = top; t->n = 0;
    for (int i = 0; s[i] && i < 12; i++, t->n++) {
        t->x[i] = x;
        t->w[i] = in_glyph_w(s[i], hw) * cap;
        x += t->w[i] + track;
    }
    x -= track;
    t->left = mid - x / 2;
    t->right = t->left + x;
    for (int i = 0; i < t->n; i++) t->x[i] += t->left;
}

/* ---------------------------------------------------------------- the colours and the parts (the icon's) */

#define IN_RING_IN 0.292f
#define IN_RING_ROOT 0.318f
#define IN_RING_PITCH 0.327f
#define IN_RING_H 0.019f
#define IN_SAT_PITCH (IN_RING_PITCH * 12 / 60)       /* 12 teeth to the ring's 60, the same size: they mesh */
#define IN_CUBE 0.215f                               /* the cube's half height */

static InRgb IN_DEEP, IN_EDGE, IN_GLOW, IN_CORE, IN_CYAN, IN_VIOLET, IN_AMBER, IN_BRASS_D, IN_BRASS_L, IN_BRASS_HI,
             IN_STEEL, IN_WHITE, IN_MARK;
static f32 in_sat_x[2], in_sat_y[2], in_sat_a[2];
typedef struct { InPoly shape; f32 ox, oy, inv[4], scale, dx, dy; InRgb ca, cb; } InFace;
static InFace in_face[3];
static InPoly in_play;

/* sines, sharpened as the vortex wants them, by angle (4096 to the turn); by distance: the light's fall */
static f32 in_s[4096], in_p4[4096], in_p5[4096], in_p8[4096], in_p10[4096], in_p16[4096];
static f32 in_glow_r[4096], in_core_r[4096], in_ray_r[4096];
static i32 in_ln_r[4096];                            /* ln r, 65536 to a turn's worth */
static int in_ready;

static void in_face_set(InFace *f, f32 ox, f32 oy, f32 ux, f32 uy, f32 vx, f32 vy, u32 ca, u32 cb, f32 dx, f32 dy) {
    f32 pts[8] = {ox, oy, ox + ux, oy + uy, ox + ux + vx, oy + uy + vy, ox + vx, oy + vy};
    in_poly(&f->shape, pts, 4, 0.0036f, 0.009f);
    f32 det = ux * vy - uy * vx;
    f->ox = ox; f->oy = oy;
    f->inv[0] = vy / det; f->inv[1] = -vx / det; f->inv[2] = -uy / det; f->inv[3] = ux / det;
    f->scale = tough_sqrtf(in_abs(det));
    f->ca = in_hex(ca); f->cb = in_hex(cb);
    f->dx = dx; f->dy = dy;                          /* the way it flies in from */
}

static void in_tables(void) {
    IN_DEEP = in_hex(0x0E1F45); IN_EDGE = in_hex(0x05070E);
    IN_GLOW = in_hex(0x3F86FF); IN_CORE = in_hex(0xBFE3FF);
    IN_CYAN = in_hex(0x4CC9FF); IN_VIOLET = in_hex(0x7A5CFF); IN_AMBER = in_hex(0xFFB25C);
    IN_BRASS_D = in_hex(0x6B4E22); IN_BRASS_L = in_hex(0xC9A257); IN_BRASS_HI = in_hex(0xFFE6A8);
    IN_STEEL = in_hex(0x9DB6DD); IN_WHITE = in_hex(0xFFFFFF); IN_MARK = in_hex(0x1F4AA8);
    for (int i = 0; i < 4096; i++) {
        f32 s = 0.5f + 0.5f * in_sin(i * (IN_TAU / 4096));
        in_s[i] = s; in_p4[i] = in_pow(s, 4); in_p5[i] = in_pow(s, 5); in_p8[i] = in_pow(s, 8);
        in_p10[i] = in_pow(s, 10); in_p16[i] = in_pow(s, 16);
        f32 r = (i + 0.5f) * (IN_RMAX / 4096), g = in_sat(1 - r / 0.36f), c = in_sat(1 - r / 0.2f);
        in_glow_r[i] = 0.6f * g * g * tough_sqrtf(g);
        in_core_r[i] = 0.4f * c * c;
        in_ray_r[i] = 0.10f * in_sat(1 - r / 0.42f);
        in_ln_r[i] = (i32)(in_ln(r) * (65536 / IN_TAU));
    }
    /* the two gears, upper right and lower left: the ring has a gap where a gear's tooth comes in */
    for (int i = 0; i < 2; i++) {
        f32 a = (i ? 135.0f : -45.0f) * (IN_TAU / 360), dist = IN_RING_PITCH + IN_SAT_PITCH;
        in_sat_x[i] = dist * in_cos(a);
        in_sat_y[i] = dist * in_sin(a);
        in_sat_a[i] = a + IN_TAU / 2;
    }
    /* the cube, seen from a corner: top, left, right */
    f32 R = IN_CUBE, c = R * 0.8660254f, h = R / 2;
    in_face_set(&in_face[0], -c, -h, c, -h, c, h, 0xB4D3FF, 0x8DB9FF, 0, -1);
    in_face_set(&in_face[1], -c, -h, c, h, 0, R, 0x4F90FF, 0x2F6BDC, -0.8660254f, 0.5f);
    in_face_set(&in_face[2], 0, 0, c, -h, 0, R, 0x2A5BC4, 0x183C8C, 0.8660254f, 0.5f);
    f32 tri[6] = {0.33f, 0.24f, 0.33f, 0.76f, 0.79f, 0.50f};
    in_poly(&in_play, tri, 3, 0, 0.05f);
    in_ready = 1;
}

/* brass lit from the top left; t across the part, 0..1, a bright band along its middle */
static InRgb in_brass(f32 th, f32 t) {
    f32 light = 0.5f + 0.5f * in_cos(th + 2.356f);
    InRgb base = in_mix(IN_BRASS_D, IN_BRASS_L, 0.2f + 0.75f * light);
    f32 band = 1 - in_abs(2 * t - 1);
    return in_mix(base, IN_BRASS_HI, 0.45f * band * band * light);
}

static void in_hash(int i, int j, f32 *a, f32 *b) {
    u32 h = (u32)i * 374761393u + (u32)j * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    *a = (h & 0xFFFF) / 65535.0f;
    *b = ((h >> 16) & 0xFFFF) / 65535.0f;
}

static u32 in_pack(InRgb c) {
    u32 r = (u32)(in_sat(c.r) * 255 + 0.5f), g = (u32)(in_sat(c.g) * 255 + 0.5f), b = (u32)(in_sat(c.b) * 255 + 0.5f);
    return 0xFF000000u | r << 16 | g << 8 | b;
}

/* the marks on the cube's faces, in a face's own square (0..1 each way) */
static f32 in_mark(int face, f32 a, f32 b, f32 turn) {
    if (face == 0) {                                 /* the top: a gear, turning - the engine */
        f32 x = a - 0.5f, y = b - 0.5f, r = in_len(x, y);
        f32 d = in_min(r - 0.235f, in_teeth(r, in_angle(y, x), 8, 0.22f, 0.335f, turn, 0.55f));
        return in_max(d, 0.1f - r);
    }
    if (face == 1) {                                 /* the left: >_ */
        f32 d = in_min(in_seg(a, b, 0.24f, 0.30f, 0.45f, 0.50f), in_seg(a, b, 0.45f, 0.50f, 0.24f, 0.70f));
        return in_min(d, in_seg(a, b, 0.55f, 0.70f, 0.77f, 0.70f)) - 0.058f;
    }
    return in_poly_dist(&in_play, a, b);             /* the right: play */
}

/* ---------------------------------------------------------------- the picture: what is kept, and where things are */

static u32 *in_px, *in_bg;                           /* the frame; the part of it that never moves */
static u16 *in_th, *in_r;                            /* round the machine: each pixel's angle (65536 a turn), distance */
static u8 *in_orb;                                   /* and the orbits there: the line, its glow */
static int in_w, in_h, in_bx0, in_by0, in_bx1, in_by1, in_bw;   /* the picture; the machine's box in it */
static int in_tx0, in_ty0, in_tx1, in_ty1;          /* the letters' box */
static f32 in_U, in_iU, in_cx, in_cy;                /* an icon unit in pixels, its inverse; the machine's middle */
static InText in_made, in_word;
static int in_step, in_on;
static Sound *in_snd;

static void in_free(void) {
    usize n = (usize)in_w * in_h, b = (usize)in_bw * (in_by1 - in_by0);
    if (in_px) plat_free(in_px, n * 4);
    if (in_bg) plat_free(in_bg, n * 4);
    if (in_th) plat_free(in_th, b * 2);
    if (in_r) plat_free(in_r, b * 2);
    if (in_orb) plat_free(in_orb, b * 2);
    in_px = in_bg = 0; in_th = in_r = 0; in_orb = 0;
    in_w = in_h = 0;
}

/* the part that never moves, a band of rows: the deep blue, smoke, sparks; and the machine's own maps */
static void in_still(void *ctx, int bi) {
    (void)ctx;
    int y0 = bi * IN_BAND, y1 = y0 + IN_BAND < in_h ? y0 + IN_BAND : in_h;
    f32 cell = 0.0162f * in_U;                       /* a spark at most in each little square */
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < in_w; x++) {
            f32 X = (x + 0.5f - in_cx) * in_iU, Y = (y + 0.5f - in_cy) * in_iU, r = in_len(X, Y);
            InRgb col = in_mix(IN_DEEP, IN_EDGE, audio_exp(0.8f * in_ln(in_sat(r / 0.85f) + 1e-4f)));
            f32 sx = X * 1.3f + 1.9f, sy = Y * 1.3f + 0.58f;
            f32 q1 = in_sin(sx * 2.7f + 1.3f * in_sin(sy * 2.1f + 0.7f));
            f32 q2 = in_sin(sy * 3.9f - 1.1f * q1 + 1.6f * in_sin(sx * 1.7f + 2.2f));
            f32 s1 = 0.5f + 0.5f * in_sin(sx * 1.9f + sy * 1.2f + 1.8f * q2);
            f32 s2 = 0.5f + 0.5f * in_sin(sx * 4.3f - sy * 3.1f + 1.5f * q1 + 0.9f);
            f32 hue = 0.5f + 0.5f * in_sin(sx * 1.1f - sy * 0.8f + 0.5f);
            f32 thick = 0.35f + 0.65f * in_sat(1 - r);
            col = in_add(col, in_mix(IN_VIOLET, IN_CYAN, hue), 0.13f * thick * (0.7f * in_pow(s1, 5) + 0.35f * in_pow(s2, 9)));
            if (r > 0.15f) {
                f32 gx = (x + 0.5f) / cell, gy = (y + 0.5f) / cell, ha, hb;
                int ix = (int)gx, iy = (int)gy;
                in_hash(ix, iy, &ha, &hb);
                if (ha < 0.3f) {
                    f32 dd = in_len(gx - ix - 0.15f - 0.7f * hb, gy - iy - 0.15f - 0.7f * ha) * cell;   /* in pixels */
                    f32 k = 0.45f * in_sat(1 - dd / in_max(0.0013f * in_U, 0.8f)) + 0.12f * in_sq(in_sat(1 - dd / (0.0046f * in_U)));
                    if (k > 0) col = in_add(col, in_mix(IN_CYAN, IN_WHITE, hb), k * (0.4f + ha / 0.3f * 0.6f));
                }
            }
            in_bg[(usize)y * in_w + x] = in_pack(col);
            if (y < in_by0 || y >= in_by1 || x < in_bx0 || x >= in_bx1) continue;
            usize j = (usize)(y - in_by0) * in_bw + (x - in_bx0);
            in_th[j] = (u16)(fatan2_fine((i64)(Y * 1048576), (i64)(X * 1048576)) / 4);
            in_r[j] = r < IN_RMAX ? (u16)(r * (65535 / IN_RMAX)) : 65535;
            f32 line = 0, glow = 0;                  /* two orbits crossing behind */
            for (int k = 0; k < 2; k++) {
                f32 tilt = (k ? -28.0f : 28.0f) * (IN_TAU / 360), c = in_cos(tilt), s = in_sin(tilt);
                f32 ea = 0.425f, eb = 0.128f, ex = X * c + Y * s, ey = -X * s + Y * c;
                f32 f = (ex / ea) * (ex / ea) + (ey / eb) * (ey / eb) - 1;
                f32 d = in_abs(f / in_len(2 * ex / (ea * ea), 2 * ey / (eb * eb)));
                if (d >= 0.02f) continue;
                line = in_max(line, in_sat(0.5f - (d - 0.0016f) * in_U));
                glow += in_sq(in_sat(1 - d / 0.012f));
            }
            in_orb[j * 2] = (u8)(line * 255 + 0.5f);
            in_orb[j * 2 + 1] = (u8)(in_sat(glow) * 255 + 0.5f);
        }
}

/* everything for a picture of this size */
static void in_prepare(int w, int h) {
    in_free();
    if (!in_ready) in_tables();
    in_w = w; in_h = h;
    in_U = in_min(0.62f * h, 1.05f * w);
    in_iU = 1 / in_U;
    in_cx = w * 0.5f;
    in_cy = h * 0.5f - 0.12f * in_U;
    int half = (int)(0.72f * in_U) + 2;
    in_bx0 = (int)clamp64((int)in_cx - half, 0, w); in_bx1 = (int)clamp64((int)in_cx + half, 0, w);
    in_by0 = (int)clamp64((int)in_cy - half, 0, h); in_by1 = (int)clamp64((int)in_cy + half, 0, h);
    in_bw = in_bx1 - in_bx0;
    usize n = (usize)w * h, b = (usize)in_bw * (in_by1 - in_by0);
    in_px = plat_alloc(n * 4);
    in_bg = plat_alloc(n * 4);
    in_th = plat_alloc(b * 2);
    in_r = plat_alloc(b * 2);
    in_orb = plat_alloc(b * 2);
    in_layout(&in_made, "MADE WITH", in_cx, 0.022f * in_U, 0.07f, 0.02f * in_U, in_cy + 0.506f * in_U);
    in_layout(&in_word, "TOUGH", in_cx, 0.09f * in_U, 0.105f, 0.042f * in_U, in_cy + 0.572f * in_U);
    in_tx0 = (int)clamp64((int)(in_cx - 0.46f * in_U), 0, w); in_tx1 = (int)clamp64((int)(in_cx + 0.46f * in_U), 0, w);
    in_ty0 = (int)clamp64((int)(in_made.top - 3), 0, h);
    in_ty1 = (int)clamp64((int)(in_word.top + in_word.cap * 1.5f) + 3, 0, h);
    tough_parallel(in_still, 0, (h + IN_BAND - 1) / IN_BAND);
}

/* ---------------------------------------------------------------- a frame: where every part is at time t */

typedef struct {
    f32 bgk, fade;                                   /* the still part coming up; everything going out */
    f32 vk, vr; u32 ph1, ph2, ph3, ph4, phr;         /* the vortex: strength, how far it has opened, its turning */
    f32 gk, gs;                                      /* the light in the middle: strength, size */
    f32 ok, bx[6], by[6];                            /* the orbits, their bearings */
    f32 fine, dial;                                  /* the scales, ticked on round the circle: how far */
    f32 ra, rs, rphi;                                /* the ring: there, its size, its angle */
    f32 gg[2], gph[2];                               /* the gears: size, angle */
    f32 flash, shr, shk;                             /* the lock: a flash, a ring of light going out */
    f32 ca[3], ck[3], cwhite, turn;                  /* the cube's faces: there, how far out; the top's gear */
    f32 ma, ta[5], ts[5], shine;                     /* the letters */
} InFrame;

static u32 in_turns(f32 radians) { return (u32)(i32)(radians * (65536 / IN_TAU)); }

static void in_frame(InFrame *f, f32 t) {
    f->bgk = in_smooth(0, 0.5f, t);
    f->fade = 1 - in_smooth(2.62f, 2.95f, t);
    f32 om = 0.5f * t + 1.4f * (1 - audio_exp(-2.2f * t));           /* fast at first, then a calm turning */
    f->vk = in_smooth(0.05f, 0.5f, t);
    f->vr = 0.05f + 0.8f * in_out3((t - 0.05f) / 0.7f);
    f->ph1 = in_turns(-3 * om);
    f->ph2 = in_turns(1.7f + 2.5f * om);
    f->ph3 = in_turns(0.6f - 13 * om);
    f->ph4 = in_turns(2.4f - 1.2f * om);
    f->phr = in_turns(-36 * 0.06f * t);
    f->gs = 0.12f + 0.88f * in_out3(t / 0.45f);
    f->gk = in_smooth(0, 0.2f, t) * (1 + 0.7f * audio_exp(-in_sq((t - 0.32f) / 0.16f)));
    f->ok = in_smooth(0.45f, 0.95f, t);
    for (int k = 0; k < 2; k++) {
        f32 tilt = (k ? -28.0f : 28.0f) * (IN_TAU / 360), c = in_cos(tilt), s = in_sin(tilt);
        for (int b = 0; b < 3; b++) {
            f32 a = tilt * 3 + b * IN_TAU / 3 + (k ? -0.9f : 0.9f) * t;
            f32 ex = 0.425f * in_cos(a), ey = 0.128f * in_sin(a);
            f->bx[k * 3 + b] = ex * c - ey * s;
            f->by[k * 3 + b] = ex * s + ey * c;
        }
    }
    f->fine = in_smooth(0.5f, 1.1f, t);
    f->dial = in_smooth(0.4f, 1.15f, t);
    f->ra = in_smooth(0.22f, 0.6f, t);
    f->rs = 1 + 0.3f * (1 - in_out3((t - 0.22f) / 0.6f));
    f->rphi = 0.3f * t - audio_exp(-2.6f * in_max(t - 0.22f, 0));
    for (int i = 0; i < 2; i++) {
        f->gg[i] = t < 0.78f + 0.1f * i ? 0 : in_back((t - 0.78f - 0.1f * i) / 0.32f);
        f->gph[i] = in_sat_a[i] - 5 * f->rphi;                       /* five turns to the ring's one, the other way */
    }
    for (int i = 0; i < 3; i++) {
        f32 x = (t - 0.82f - 0.07f * i) / 0.52f;
        f->ca[i] = in_smooth(0, 0.45f, x);
        f->ck[i] = 0.34f * (1 - in_out3(x));
    }
    f32 since = t - IN_LOCK;
    f->flash = since < 0 ? 0 : audio_exp(-since / 0.16f);
    f->shk = since < 0 ? 0 : audio_exp(-since / 0.2f);
    f->shr = 0.2f + 1.1f * since;
    f->cwhite = 0.55f * f->flash;
    f->turn = 0.9f * t;
    f->ma = in_smooth(1.5f, 1.85f, t);
    for (int i = 0; i < 5; i++) {
        f32 x = (t - 1.55f - 0.06f * i) / 0.36f;
        f->ta[i] = in_smooth(0, 1, x);
        f->ts[i] = 0.4f * (1 - in_out3(x));
    }
    f->shine = (t - 2.0f) / 0.5f;
}

/* the machine and the cube over a pixel of its box */
static InRgb in_machine(const InFrame *f, InRgb col, int x, int y) {
    usize j = (usize)(y - in_by0) * in_bw + (x - in_bx0);
    u32 r16 = in_r[j], th16 = in_th[j];
    if (r16 == 65535) return col;
    int ri = (int)(r16 >> 4);
    f32 r = r16 * (IN_RMAX / 65535.0f), th = th16 * (IN_TAU / 65536), aa = in_iU;
    f32 X = (x + 0.5f - in_cx) * in_iU, Y = (y + 0.5f - in_cy) * in_iU;

    /* the vortex: threads of light turning into the depth, opening from the middle */
    if (r > 0.05f && r < 0.66f) {
        f32 fall = in_sat((r - 0.05f) / 0.12f) * in_sat((0.66f - r) / 0.4f) * in_sat((f->vr - r) / 0.14f) * f->vk;
        if (fall > 0) {
            u32 L = (u32)in_ln_r[ri];
            f32 s1 = in_p4[((th16 * 3 + L * 15 / 2 + f->ph1) >> 4) & 4095];
            f32 s2 = in_p5[((th16 * 5 - L * 11 + f->ph2) >> 4) & 4095];
            f32 s3 = in_p8[((th16 * 11 + L * 19 + f->ph3) >> 4) & 4095];
            u32 a4 = ((th16 * 2 - L * 4 + f->ph4) >> 4) & 4095;
            col = in_add(col, IN_CYAN, fall * (0.42f * s1 + 0.2f * s3) * (0.6f + 0.4f * in_s[a4]));
            col = in_add(col, IN_VIOLET, fall * 0.34f * s2);
            col = in_add(col, IN_AMBER, fall * 0.12f * in_p10[a4] * in_p10[((th16 * 3 + L * 15 / 2 + f->ph1) >> 4) & 4095]);
        }
    }
    int gi = (int)(r / f->gs * (4096 / IN_RMAX));    /* the light: rays, the blue round the middle, the bright centre */
    if (gi < 4096) {
        col = in_add(col, IN_GLOW, in_glow_r[gi] * f->gk);
        col = in_add(col, IN_CORE, (in_core_r[gi] + in_ray_r[gi] * in_p16[((th16 * 36 + f->phr) >> 4) & 4095]) * f->gk);
    }

    /* the orbits, bearings riding on them */
    if (f->ok > 0 && (in_orb[j * 2] | in_orb[j * 2 + 1])) {
        col = in_mix(col, in_mix(IN_CYAN, IN_WHITE, 0.4f), 0.75f * f->ok * in_orb[j * 2] * (1 / 255.0f));
        col = in_add(col, IN_CYAN, 0.25f * f->ok * in_orb[j * 2 + 1] * (1 / 255.0f));
        for (int b = 0; b < 6; b++) {
            if (in_abs(X - f->bx[b]) > 0.012f || in_abs(Y - f->by[b]) > 0.012f) continue;
            f32 dd = in_len(X - f->bx[b], Y - f->by[b]);
            col = in_ink(col, dd - 0.0075f, IN_STEEL, aa, f->ok);
            col = in_ink(col, dd - 0.003f, IN_WHITE, aa, f->ok);
        }
    }

    /* the fine scale: 120 marks, longer every 10, ticked on against the clock */
    if (f->fine > 0 && r > 0.244f && r < 0.272f) {
        f32 step = IN_TAU / 120, k = in_round(th / step), a = th - k * step;
        f32 at = 0.75f - k / 120;                    /* how far round from the top, the other way */
        at -= in_floor(at);
        if (at <= f->fine) {
            f32 inner = ((i64)k % 10 == 0) ? 0.247f : 0.255f;
            col = in_ink(col, in_max(in_max(in_abs(r * in_sin(a)) - 0.0011f, inner - r), r - 0.265f), IN_STEEL, aa, 0.9f);
        }
        at = 0.75f - th * (1 / IN_TAU);
        at -= in_floor(at);
        if (at <= f->fine) col = in_ink(col, in_abs(r - 0.2665f) - 0.0012f, IN_STEEL, aa, 1);
    }

    /* the toothed ring, its lightening holes, a turned groove: spinning in from a little larger */
    f32 rr = r / f->rs;
    if (f->ra > 0 && rr > IN_RING_IN - 0.01f && rr < IN_RING_PITCH + IN_RING_H) {
        f32 ta = th - f->rphi, ar = aa / f->rs;
        f32 d = in_max(in_min(rr - IN_RING_ROOT, in_teeth(rr, ta, 60, IN_RING_ROOT - 0.004f, IN_RING_PITCH + IN_RING_H * 0.5f, 0, 0.5f)),
                       IN_RING_IN - rr);
        f32 hs = IN_TAU / 12, ha = ta - hs / 2;
        ha -= in_round(ha / hs) * hs;
        d = in_max(d, -(in_len(rr * in_cos(ha) - 0.305f, rr * in_sin(ha)) - 0.0078f));
        f32 a = in_sat(0.5f - d / ar) * f->ra;
        if (a > 0) {
            InRgb c = in_brass(th, in_sat((rr - IN_RING_IN) / (IN_RING_PITCH + IN_RING_H * 0.5f - IN_RING_IN)));
            c = in_mix(c, IN_BRASS_HI, 0.5f * in_sat(1 + d / 0.0025f) * in_sat(0.5f + 0.5f * in_cos(th + 2.356f)));   /* bevel */
            col = in_mix(col, c, a);
        }
        col = in_ink(col, in_abs(rr - 0.2985f) - 0.0009f, IN_BRASS_D, ar, 0.6f * f->ra);
    }

    /* the dial: 60 marks, longer every 5, and its thin ring, ticked on with the clock; the newest shines */
    if (f->dial > 0 && r > 0.335f && r < 0.39f) {
        f32 step = IN_TAU / 60, k = in_round(th / step), a = th - k * step;
        f32 at = k / 60 + 0.25f;
        at -= in_floor(at);
        if (at <= f->dial) {
            int major = (i64)k % 5 == 0;
            f32 d = in_max(in_max(in_abs(r * in_sin(a)) - (major ? 0.0024f : 0.0013f), (major ? 0.343f : 0.354f) - r), r - 0.369f);
            f32 fresh = f->dial < 1 ? in_sat(1 - (f->dial - at) / 0.06f) : 0;
            col = in_ink(col, d, in_mix(in_brass(th, 0.5f), IN_WHITE, 0.8f * fresh), aa, 1);
        }
        at = th * (1 / IN_TAU) + 0.25f;
        at -= in_floor(at);
        if (at <= f->dial) {
            f32 fresh = f->dial < 1 ? in_sat(1 - (f->dial - at) / 0.06f) : 0;
            col = in_ink(col, in_max(in_abs(r - 0.3765f) - 0.0035f, 0),
                         in_mix(in_brass(th, in_sat((r - 0.373f) / 0.007f)), IN_WHITE, 0.8f * fresh), aa, 1);
        }
    }

    /* the two gears, dropped in, turning with the ring */
    for (int i = 0; i < 2; i++) {
        f32 g = f->gg[i];
        if (g < 0.02f) continue;
        f32 lx = (X - in_sat_x[i]) / g, ly = (Y - in_sat_y[i]) / g;
        if (in_abs(lx) > 0.09f || in_abs(ly) > 0.09f) continue;
        f32 d = in_gear(lx, ly, 12, IN_SAT_PITCH, IN_RING_H, f->gph[i], 0.011f, 0.024f, 0.045f, 5);
        f32 a = in_sat(0.5f - d * g / aa);
        if (a > 0) {
            f32 lt = in_angle(ly, lx), lr = in_len(lx, ly);
            InRgb c = in_brass(lt, in_sat(lr / (IN_SAT_PITCH + IN_RING_H * 0.5f)));
            c = in_mix(c, IN_BRASS_HI, 0.5f * in_sat(1 + d / 0.0022f) * in_sat(0.5f + 0.5f * in_cos(lt + 2.356f)));
            col = in_mix(col, c, a);
            col = in_ink(col, in_abs(lr - 0.017f) - 0.0008f, IN_BRASS_D, aa / g, 0.7f * a);
        }
    }

    /* the lock: light from behind the cube, and a ring of it going out */
    if (f->flash > 0.003f) col = in_add(col, IN_CORE, 0.8f * f->flash * in_sq(in_sat(1 - r / 0.55f)));
    if (f->shk > 0.003f) col = in_add(col, IN_CORE, 0.5f * f->shk * in_sq(in_sat(1 - in_abs(r - f->shr) / 0.03f)));

    /* the cube: three faces flying together */
    for (int i = 0; i < 3; i++) {
        const InFace *c = &in_face[i];
        if (f->ca[i] <= 0) continue;
        f32 fx = X - c->dx * f->ck[i], fy = Y - c->dy * f->ck[i];
        if (in_abs(fx) > IN_CUBE || in_abs(fy) > IN_CUBE + 0.01f) continue;
        f32 d = in_poly_dist(&c->shape, fx, fy), a = in_sat(0.5f - d / aa) * f->ca[i];
        if (a <= 0) continue;
        InRgb k = in_mix(c->ca, c->cb, in_sat((fy + IN_CUBE) / (2 * IN_CUBE)));
        k = in_mix(k, IN_WHITE, 0.35f * in_sat(1 + d / 0.004f));     /* a polished edge */
        f32 ua = c->inv[0] * (fx - c->ox) + c->inv[1] * (fy - c->oy), ub = c->inv[2] * (fx - c->ox) + c->inv[3] * (fy - c->oy);
        if (ua > -0.05f && ua < 1.05f && ub > -0.05f && ub < 1.05f) {
            f32 m = in_sat(0.5f - in_mark(i, ua, ub, f->turn) * c->scale / aa);
            if (m > 0) k = in_mix(k, i ? IN_WHITE : IN_MARK, 0.97f * m);
        }
        col = in_mix(col, in_mix(k, IN_WHITE, f->cwhite), a);
    }
    return col;
}

/* MADE WITH, small and in steel between two brass lines; TOUGH in brass, letter by letter, a shine crossing it */
static InRgb in_letters(const InFrame *f, InRgb col, int x, int y) {
    f32 px = x + 0.5f, py = y + 0.5f;
    if (f->ma > 0) {
        const InText *t = &in_made;
        if (py > t->top - 2 && py < t->top + t->cap + 2) {
            for (int i = 0; i < t->n; i++) {
                if (t->s[i] == ' ' || px < t->x[i] - 2 || px > t->x[i] + t->w[i] + 2) continue;
                f32 d = in_glyph(t->s[i], (px - t->x[i]) / t->cap, (py - t->top) / t->cap, t->hw);
                col = in_ink(col, d * t->cap, IN_STEEL, 1, 0.95f * f->ma);
            }
            f32 gap = 0.03f * in_U, len = 0.1f * in_U * f->ma, thick = in_max(0.0016f * in_U, 0.6f), my = t->top + t->cap / 2;
            for (int s = -1; s <= 1; s += 2) {                           /* the lines, growing outwards */
                f32 mx = s < 0 ? t->left - gap - len / 2 : t->right + gap + len / 2;
                col = in_ink(col, in_round_rect(px - mx, py - my, len / 2, thick, thick), IN_BRASS_L, 1, f->ma);
            }
        }
    }
    const InText *t = &in_word;
    for (int i = 0; i < t->n; i++) {
        if (f->ta[i] <= 0 || px < t->x[i] - 2 || px > t->x[i] + t->w[i] + 2) continue;
        f32 v = (py - t->top) / t->cap - f->ts[i];                       /* each letter rises into its place */
        if (v < -0.05f || v > 1.05f) continue;
        f32 d = in_glyph(t->s[i], (px - t->x[i]) / t->cap, v, t->hw);
        f32 a = in_sat(0.5f - d * t->cap) * f->ta[i];
        if (a <= 0) continue;
        InRgb c = in_mix(IN_BRASS_HI, IN_BRASS_L, in_sat(v * 1.25f));
        c = in_mix(c, IN_BRASS_D, 0.4f * in_sat((v - 0.55f) / 0.45f));
        c = in_mix(c, IN_WHITE, 0.3f * in_sat(1 + d * t->cap / (0.035f * t->cap)) * in_sat(1 - v * 1.6f));   /* a lit edge */
        f32 sx = t->left - 0.12f * in_U + (t->right - t->left + 0.24f * in_U) * f->shine + (v - 0.5f) * t->cap * -0.6f;
        c = in_mix(c, IN_WHITE, 0.9f * audio_exp(-in_sq((px - sx) / (0.045f * in_U))));
        col = in_mix(col, c, a);
    }
    return col;
}

/* the still part alone, at strength k: most of a row */
static void in_plain(u32 *out, const u32 *bg, int x0, int x1, f32 k) {
    u32 ki = (u32)(in_sat(k) * 256 + 0.5f);
    if (x0 >= x1) return;
    if (ki >= 256) { mem_copy(out + x0, bg + x0, (usize)(x1 - x0) * 4); return; }
    if (!ki) { mem_fill32(out + x0, 0xFF000000u, (usize)(x1 - x0)); return; }
    for (int x = x0; x < x1; x++) {
        u32 c = bg[x];
        out[x] = 0xFF000000u | ((((c & 0xFF00FF) * ki) >> 8) & 0xFF00FF) | ((((c & 0x00FF00) * ki) >> 8) & 0x00FF00);
    }
}

static void in_rows(void *ctx, int bi) {
    const InFrame *f = ctx;
    int y0 = bi * IN_BAND, y1 = y0 + IN_BAND < in_h ? y0 + IN_BAND : in_h;
    f32 k = f->bgk * f->fade;
    for (int y = y0; y < y1; y++) {
        u32 *out = in_px + (usize)y * in_w;
        const u32 *bg = in_bg + (usize)y * in_w;
        int box = y >= in_by0 && y < in_by1, text = y >= in_ty0 && y < in_ty1 && (f->ma > 0 || f->ta[0] > 0);
        int x0 = in_w, x1 = 0;                       /* the part of the row that is more than the still picture */
        if (f->fade <= 0) box = text = 0;
        if (box) { x0 = in_bx0; x1 = in_bx1; }
        if (text) { x0 = x0 < in_tx0 ? x0 : in_tx0; x1 = x1 > in_tx1 ? x1 : in_tx1; }
        if (x0 >= x1) { in_plain(out, bg, 0, in_w, k); continue; }
        in_plain(out, bg, 0, x0, k);
        in_plain(out, bg, x1, in_w, k);
        for (int x = x0; x < x1; x++) {
            u32 b = bg[x];
            f32 s = f->bgk * (1 / 255.0f);
            InRgb col = {((b >> 16) & 255) * s, ((b >> 8) & 255) * s, (b & 255) * s};
            if (box && x >= in_bx0 && x < in_bx1) col = in_machine(f, col, x, y);
            if (text && x >= in_tx0 && x < in_tx1) col = in_letters(f, col, x, y);
            col.r *= f->fade; col.g *= f->fade; col.b *= f->fade;
            out[x] = in_pack(col);
        }
    }
}

/* ---------------------------------------------------------------- its sound, made here too
 * A low swell and a breath of air as the vortex opens, the dial's ticks, and at the lock a soft thump under
 * a bell of four partials (two fifths apart, an octave over), ringing out. */

static void in_sound(void) {
    Sound *s = sound_new(3.3f), *p;
    p = sound_new(1.75f);                            /* the swell */
    synth_tone(p, 0, 0, 46, 92, WAVE_SINE, 0.7f);
    synth_tone(p, 0, 0, 92, 184, WAVE_TRIANGLE, 0.1f);
    synth_adsr(p, 1.4f, 0.33f, 0, 0.01f);
    synth_adsr(p, 1.4f, 0.33f, 0, 0.01f);
    synth_add(s, p, 0, 0.55f);
    sound_free(p);
    p = sound_new(1.75f);                            /* the air */
    synth_tone(p, 0, 0, 0, 0, WAVE_NOISE, 1);
    synth_lowpass(p, 650, 0.7f);
    synth_lowpass(p, 900, 0.7f);
    synth_adsr(p, 1.4f, 0.33f, 0, 0.01f);
    synth_adsr(p, 1.4f, 0.33f, 0, 0.01f);
    synth_add(s, p, 0, 0.5f);
    sound_free(p);
    p = sound_new(0.04f);                            /* a tick: one for each long mark of the dial */
    synth_tone(p, 0, 0, 0, 0, WAVE_NOISE, 1);
    synth_highpass(p, 2600, 0.9f);
    synth_decay(p, 0, 0.004f);
    for (int i = 0; i < 12; i++) synth_add(s, p, 0.42f + i * (0.7f / 12), 0.1f + 0.012f * i);
    sound_free(p);
    p = sound_new(0.5f);                             /* the lock: the thump */
    synth_tone(p, 0, 0, 120, 40, WAVE_SINE, 1);
    synth_adsr(p, 0.003f, 0, 1, 0.05f);
    synth_decay(p, 0, 0.1f);
    synth_add(s, p, IN_LOCK - 0.01f, 0.8f);
    sound_free(p);
    static const f32 bell[4][3] = {{523.25f, 0.5f, 0.55f}, {783.99f, 0.34f, 0.45f}, {1046.5f, 0.24f, 0.33f}, {1567.98f, 0.1f, 0.22f}};
    Sound *b = sound_new(1.85f);                     /* and the bell */
    for (int i = 0; i < 4; i++) {
        p = sound_new(1.85f);
        synth_tone(p, 0, 0, bell[i][0], bell[i][0], WAVE_SINE, bell[i][1]);
        synth_adsr(p, 0.004f, 0, 1, 0.3f);
        synth_decay(p, 0, bell[i][2]);
        synth_add(b, p, 0, 1);
        sound_free(p);
    }
    synth_echo(b, 0.19f, 0.28f);
    synth_add(s, b, IN_LOCK, 0.55f);
    sound_free(b);
    synth_normalize(s, 0.85f);
    synth_adsr(s, 0.002f, 0, 1, 0.45f);
    in_snd = s;
}

/* ---------------------------------------------------------------- the three calls */

void intro_start(void) {
    in_step = 0;
    in_on = 1;
    if (!tough_intro_sound) return;                  /* the game wants it silent */
    if (!in_snd) in_sound();
    snd_play(in_snd, 0.5f, 0, 1, 0);
}

int intro_update(void) {
    if (!in_on) return 0;
    if (++in_step < IN_STEPS) return 1;
    in_on = 0;                                       /* over: nothing of it stays */
    in_free();
    if (in_snd) sound_free(in_snd);
    in_snd = 0;
    return 0;
}

void intro_draw(void) {
    if (!in_on) { gfx_clear(0); return; }
    if (gfx_w != in_w || gfx_h != in_h) in_prepare(gfx_w, gfx_h);
    InFrame f;
    f32 t = ((f32)(in_step - 1) + (f32)tough_alpha / FX) * (1.0f / 60);
    in_frame(&f, t < 0 ? 0 : t);
    tough_parallel(in_rows, &f, (in_h + IN_BAND - 1) / IN_BAND);
    gfx_blit(in_px, in_w, in_h, 0, 0);
}
