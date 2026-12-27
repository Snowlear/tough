/* Tough's intro: under five seconds shown before every game made with the engine (tough_run plays it before the
 * game's init). Not a film: every frame is drawn here, from shapes, at the window's own size - the machine of
 * tools/launcher/DESIGN.md, drafted and then made. A drawing sheet seen low and from the side, its grid running
 * off into the distance; as the eye glides over it and rises to look straight down, the machine is drafted on it
 * stroke by stroke, a bright point where the pen is; then, from the middle out, the drawing becomes the thing:
 * brass and blue flood into the lines and the ring starts to turn; MADE WITH TOUGH; and out to black.
 *
 *   intro_start()     once
 *   intro_update()    every update step; 0 once it is over (its memory given back)
 *   intro_draw()      every frame while it plays
 *
 * Its sound is the game's choice: tough_intro_sound = 0 before tough_run, and it plays silent.
 *
 * How: the picture is made on the CPU, on every core, and shown with gfx_blit, so the GPU and the CPU
 * renderer show the same thing. A frame is made as light, not as colours: every core takes bands of rows, and
 * for each row fills r, g, b for every pixel as floats - the sheet, then lines and dots of light added over it,
 * then the machine and the words from their distances. Light may go past white: at the end a row is rolled off
 * to the screen's range, dithered, and written.
 *
 * In four parts: the shapes, the letters and the cube, as distances; the picture (rows of light, lines of
 * light, an eye in space, the mark); the intro itself; the three calls. Other intros made the same way are
 * kept in examples/intros (a_vortex.c, b_orrery.c, d_field.c; the launcher lists a program for each): one of
 * them takes this one's place by replacing the third part (CAND_STEPS, cand_prepare, cand_frame, cand_row,
 * cand_sound) and bringing along what it uses of examples/intros/kit.h. */
#include "tough.h"

int tough_intro = 1, tough_intro_sound = 1;

/* The square root and the sine, in line and without a division: the shapes ask for them at every pixel.
 * 1 / sqrt(x) is a guess from the bits, refined twice; the sine is audio_sin's own curve. */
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

#define IN_TAU 6.28318531f

typedef struct { f32 r, g, b; } InRgb;

static InRgb in_hex(u32 v) { InRgb c = {((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f}; return c; }
static InRgb in_mix(InRgb a, InRgb b, f32 t) { InRgb c = {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; return c; }
static InRgb in_add(InRgb a, InRgb l, f32 k) { InRgb c = {a.r + l.r * k, a.g + l.g * k, a.b + l.b * k}; return c; }
static f32 in_sat(f32 v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static f32 in_min(f32 a, f32 b) { return a < b ? a : b; }
static f32 in_max(f32 a, f32 b) { return a > b ? a : b; }
static f32 in_abs(f32 a) { return a < 0 ? -a : a; }
static f32 in_sq(f32 a) { return a * a; }
static f32 in_sin(f32 x) { return ik_sin(x); }
static f32 in_cos(f32 x) { return ik_sin(x + 1.57079633f); }
static f32 in_len(f32 x, f32 y) { return ik_sqrt(x * x + y * y); }
static f32 in_round(f32 v) { return (f32)(i64)(v < 0 ? v - 0.5f : v + 0.5f); }
static f32 in_floor(f32 v) { f32 t = (f32)(i64)v; return t > v ? t - 1 : t; }
static f32 in_angle(f32 y, f32 x) { return (f32)fatan2_fine((i64)(y * 1048576), (i64)(x * 1048576)) * (IN_TAU / 262144); }

/* the ways a part arrives: smoothly between two moments; past its place and back */
static f32 in_smooth(f32 a, f32 b, f32 t) { t = in_sat((t - a) / (b - a)); return t * t * (3 - 2 * t); }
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

static InRgb IN_GLOW, IN_CORE, IN_BRASS_D, IN_BRASS_L, IN_BRASS_HI, IN_STEEL, IN_WHITE, IN_MARK;
static f32 in_sat_x[2], in_sat_y[2], in_sat_a[2];
typedef struct { InPoly shape; f32 ox, oy, inv[4], scale, dx, dy; InRgb ca, cb; } InFace;
static InFace in_face[3];
static InPoly in_play;

static int in_ready;

static void in_face_set(InFace *f, f32 ox, f32 oy, f32 ux, f32 uy, f32 vx, f32 vy, u32 ca, u32 cb, f32 dx, f32 dy) {
    f32 pts[8] = {ox, oy, ox + ux, oy + uy, ox + ux + vx, oy + uy + vy, ox + vx, oy + vy};
    in_poly(&f->shape, pts, 4, 0.0036f, 0.009f);
    f32 det = ux * vy - uy * vx;
    f->ox = ox; f->oy = oy;
    f->inv[0] = vy / det; f->inv[1] = -vx / det; f->inv[2] = -uy / det; f->inv[3] = ux / det;
    f->scale = ik_sqrt(in_abs(det));
    f->ca = in_hex(ca); f->cb = in_hex(cb);
    f->dx = dx; f->dy = dy;                          /* the way it flies in from */
}

static void in_tables(void) {
    IN_GLOW = in_hex(0x3F86FF); IN_CORE = in_hex(0xBFE3FF);
    IN_BRASS_D = in_hex(0x6B4E22); IN_BRASS_L = in_hex(0xC9A257); IN_BRASS_HI = in_hex(0xFFE6A8);
    IN_STEEL = in_hex(0x9DB6DD); IN_WHITE = in_hex(0xFFFFFF); IN_MARK = in_hex(0x1F4AA8);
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

/* ================================================================ how a picture is made: light, row by row */

#define IK_BAND 16                                   /* rows a core takes at a time */

/* the intro itself gives these (the third part of this file) */
static void cand_prepare(void);                      /* once for a picture size: what it keeps for it */
static void cand_frame(f32 t);                       /* where everything is t seconds in: the lines of light, the mark */
static void cand_row(f32 *row, int y);               /* one row of the picture: r, g, b for each pixel */
static Sound *cand_sound(void);                      /* its sound, made in code (0: it has none) */

/* ---------------------------------------------------------------- small maths */

/* the angle of (x, y) in turns, -0.5 .. 0.5 */
static inline f32 ik_atan2t(f32 y, f32 x) {
    f32 ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, hi = ax > ay ? ax : ay, lo = ax > ay ? ay : ax;
    f32 a = lo / (hi + 1e-20f), s = a * a;
    f32 r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return (y < 0 ? -r : r) * 0.159154943f;
}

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

static u32 *ik_px;                                   /* the frame */
static f32 *ik_rows;                                 /* a row of light for each band */
static int ik_w, ik_h, ik_nb;                        /* the picture, its bands */
static f32 ik_U, ik_iU, ik_cx, ik_cy;                /* an icon unit in pixels, its inverse; the machine's middle */
static f32 ik_fade = 1;                              /* the whole frame, 0 black .. 1 */
static f32 ik_dither[8][8];
static InText ik_made, ik_word;                      /* the words, laid out on the sheet (icon units) */

static void ik_free(void) {
    usize n = (usize)ik_w * ik_h;
    if (ik_px) plat_free(ik_px, n * 4);
    if (ik_rows) plat_free(ik_rows, (usize)ik_nb * (ik_w + 2) * 3 * sizeof(f32));
    ik_px = 0; ik_rows = 0;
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
 * The machine (the fine scale, the toothed ring, the dial, two gears, the cube) and the words, drawn through a
 * map from the screen to the sheet they lie on, so they are shown at any size and from any side; and either
 * solid, or as drawn lines (a drawing of the machine), or one turning into the other from the middle out. */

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

/* The version is ink on the same sheet, before tone mapping and the fade to black.
 * Tiny single-stroke figures, independent of game fonts. Paths are pairs of x,y digits
 * in a 4 by 6 box, with y down. The small v is only four units tall. */
static const char ik_version[] = "v" TOUGH_VERSION;

static f32 ik_figure(char c, f32 x, f32 y) {
    static const char *const paths[] = {
        "", "022026", "01103041420646", "004023334445361605", "36300444",
        "400003334445361605", "4020020516364544331304", "004016",
        "1333424130100102133344453616050413", "4233130201103041442606"
    };
    if (c == '.') return in_len(x, y - 6) - 0.12f;
    if (c == '0') return in_abs(in_round_rect(x - 2, y - 3, 2, 3, 2));
    if (c != 'v' && (c < '1' || c > '9')) return 100;
    const char *p = c == 'v' ? "022642" : paths[c - '0'];
    f32 d = c == '1' ? in_seg(x, y, 0, 6, 4, 6) : 100;
    for (; p[2]; p += 2)
        d = in_min(d, in_seg(x, y, p[0] - '0', p[1] - '0', p[2] - '0', p[3] - '0'));
    return d;
}

typedef struct { f32 x, y, scale; } IkVersion;
static IkVersion ik_version_layout(void) {
    int l = 0, t = 0, r = 0, b = 0;
#ifdef TOUGH_SAFE_INSETS
    plat_safe_insets(&l, &t, &r, &b);                 /* play_intro uses the view's own pixels */
#endif
    int w = ik_w - l - r, h = ik_h - t - b, span = -3;
    for (const char *p = ik_version; *p; p++) span += *p == '.' ? 3 : 7;
    f32 side = in_min(w, h), s = in_max(1.25f, side / 480);
    s = in_min(s, in_min(w / (f32)(span + 6), h / 24.0f));
    f32 base = ik_h - b - in_max(4, in_round(side * 0.045f)); /* clear of home indicators */
    return (IkVersion){l + (w - span * s) * 0.5f, base - 6 * s, s};
}

static void ik_version_row(f32 *row, int y, const IkVersion *v) {
    f32 s = v->scale, dy = y + 0.5f - v->y;
    if (s < 0.5f || dy < -2 * s || dy > 8 * s) return;
    f32 x = v->x;
    for (const char *p = ik_version; *p; p++) {
        f32 width = *p == '.' ? 0 : 4 * s;
        for (int i = (int)(x - 1.5f * s); i < x + width + 1.5f * s && i < ik_w; i++) {
            f32 d = ik_figure(*p, (i + 0.5f - x) / s, dy / s);
            f32 a = in_sat(0.5f + (0.48f - d) * s) * 0.52f;
            f32 *px = row + i * 3;
            px[0] += (0.84f - px[0]) * a;
            px[1] += (0.92f - px[1]) * a;
            px[2] += (1.00f - px[2]) * a;
        }
        x += width + 3 * s;
    }
}

static void ik_band(void *ctx, int bi) {
    int y0 = bi * IK_BAND, y1 = y0 + IK_BAND < ik_h ? y0 + IK_BAND : ik_h;
    f32 *row = ik_rows + (usize)bi * (ik_w + 2) * 3;
    for (int y = y0; y < y1; y++) {
        cand_row(row, y);
        ik_version_row(row, y, ctx);
        ik_pack_row(row, y);
    }
}

static void ik_render(f32 t) {                       /* the picture t seconds in, into ik_px */
    ik_nprim = 0;
    ik_fade = 1;
    cand_frame(t);
    ik_bucket();
    IkVersion version = ik_version_layout();
    tough_parallel(ik_band, &version, ik_nb);
}

static void ik_end(void) {                           /* over: all of it given back */
    ik_free();
    if (ik_prim) plat_free(ik_prim, (usize)ik_cap_prim * sizeof(IkPrim));
    if (ik_bkt) plat_free(ik_bkt, (usize)ik_cap_bkt * 4);
    if (ik_items) plat_free(ik_items, (usize)ik_cap_items * 4);
    ik_prim = 0; ik_bkt = ik_items = 0;
    ik_nprim = ik_cap_prim = ik_cap_bkt = ik_cap_items = 0;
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

/* ---------------------------------------------------------------- the intro itself: the Blueprint
 * A drawing sheet seen low and from the side, its grid running off into the distance. As the eye glides over
 * it and rises to look straight down, the machine is drafted on it stroke by stroke, a bright point where the
 * pen is: centre lines, the scales ticked round, the ring's teeth, the cube's edges, the gears, dimensions
 * with their arrows and figures, and the words between their guide lines. Then, from the middle out, the
 * drawing becomes the thing: brass and blue flood into the lines, the ring starts to turn, and the drafting
 * fades back into the paper.
 *
 * How: the sheet is a plane in space. Its grid is found for every pixel by going back from the screen to the
 * sheet (the eye's homography, inverted), each line as wide as a pixel is there, so it stays smooth right up
 * to the horizon. The machine and the words are the same shapes the solid ones are, drawn as outlines through
 * the same map. The rest of the drafting is strokes with a time each, put through the eye as lines of light. */
#define CAND_STEPS 282                               /* 4.7 seconds */
#define C_LIVE 2.5f                                  /* the drawing becomes the thing */
#define C_STROKES 1400

typedef struct { f32 x0, y0, x1, y1, t0, t1, k; } CStroke;   /* on the sheet; drawn from t0 to t1; how strong */
static CStroke c_st[C_STROKES];
static int c_n;
static IkMark c_mark;
static struct { f32 a[9], h[9], lw, k; InRgb paper, edge, ink; } c_v;

static void c_line(f32 x0, f32 y0, f32 x1, f32 y1, f32 t0, f32 t1, f32 k) {
    if (c_n >= C_STROKES) return;
    CStroke s = {x0, y0, x1, y1, t0, t1, k};
    c_st[c_n++] = s;
}

/* a line in dashes `on` long with `off` between, drawn one after another */
static void c_dash(f32 x0, f32 y0, f32 x1, f32 y1, f32 t0, f32 t1, f32 k, f32 on, f32 off) {
    f32 len = in_len(x1 - x0, y1 - y0), dx = (x1 - x0) / len, dy = (y1 - y0) / len;
    for (f32 a = 0; a < len; a += on + off) {
        f32 b = in_min(a + on, len);
        c_line(x0 + dx * a, y0 + dy * a, x0 + dx * b, y0 + dy * b, t0 + (t1 - t0) * a / len, t0 + (t1 - t0) * b / len, k);
    }
}

/* an arc in n pieces; every `skip`th left out (0: none) */
static void c_arc(f32 cx, f32 cy, f32 r, f32 a0, f32 a1, int n, f32 t0, f32 t1, f32 k, int skip) {
    for (int i = 0; i < n; i++) {
        if (skip && i % skip == skip - 1) continue;
        f32 a = a0 + (a1 - a0) * i / n, b = a0 + (a1 - a0) * (i + 1) / n;
        c_line(cx + r * in_cos(a), cy + r * in_sin(a), cx + r * in_cos(b), cy + r * in_sin(b),
               t0 + (t1 - t0) * i / n, t0 + (t1 - t0) * (i + 1) / n, k);
    }
}

/* an arrow's head, its point at (x, y), pointing along (dx, dy) (a unit) */
static void c_head(f32 x, f32 y, f32 dx, f32 dy, f32 t0, f32 k) {
    for (int s = -1; s <= 1; s += 2)
        c_line(x, y, x - 0.03f * dx + s * 0.009f * dy, y - 0.03f * dy - s * 0.009f * dx, t0, t0 + 0.06f, k);
}

/* figures as a draughtsman's stencil gives them: seven bars each; also '.', 'T' and 'o' (the diameter sign) */
static void c_text(const char *s, f32 x, f32 y, f32 h, f32 t0, f32 k) {
    static const u8 bars[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    static const f32 bar[7][4] = {{0, 0, 1, 0}, {1, 0, 1, 0.5f}, {1, 0.5f, 1, 1}, {0, 1, 1, 1}, {0, 0.5f, 0, 1}, {0, 0, 0, 0.5f}, {0, 0.5f, 1, 0.5f}};
    f32 w = 0.55f * h;
    for (; *s; s++, t0 += 0.035f) {
        if (*s >= '0' && *s <= '9') {
            for (int b = 0; b < 7; b++)
                if (bars[*s - '0'] >> b & 1) c_line(x + bar[b][0] * w, y + bar[b][1] * h, x + bar[b][2] * w, y + bar[b][3] * h, t0, t0 + 0.05f, k);
        } else if (*s == 'T') {
            c_line(x, y, x + w, y, t0, t0 + 0.05f, k);
            c_line(x + w / 2, y, x + w / 2, y + h, t0, t0 + 0.05f, k);
        } else if (*s == 'o') {
            c_arc(x + w / 2, y + h / 2, w * 0.55f, 0, IN_TAU, 10, t0, t0 + 0.05f, k, 0);
            c_line(x - 0.1f * w, y + h, x + 1.1f * w, y, t0, t0 + 0.05f, k);
        } else if (*s == '.') {
            c_line(x, y + h, x + 0.12f * h, y + h, t0, t0 + 0.03f, k);
            x += 0.35f * h - (w + 0.3f * h);
        }
        x += w + 0.3f * h;
    }
}

/* what is drafted round the machine, and when */
static void c_drafting(void) {
    c_n = 0;
    c_dash(-0.64f, 0, 0.64f, 0, 0.1f, 0.6f, 0.7f, 0.07f, 0.025f);                /* the centre lines */
    c_dash(0, -0.64f, 0, 0.47f, 0.22f, 0.7f, 0.7f, 0.07f, 0.025f);
    c_arc(0, 0, 0.47f, 0.6f, 0.6f + IN_TAU, 96, 0.4f, 1.2f, 0.45f, 3);           /* the circle it all fits in */
    for (int i = 0; i < 3; i++) {                                                 /* the cube's three axes */
        f32 a = (-90 + 120.0f * i) * (IN_TAU / 360);
        c_dash(0, 0, 0.27f * in_cos(a), 0.27f * in_sin(a), 0.75f + 0.08f * i, 0.95f + 0.08f * i, 0.5f, 0.03f, 0.015f);
    }
    /* the dial's width, above it */
    c_line(-0.3765f, -0.41f, -0.3765f, -0.545f, 1.0f, 1.12f, 0.6f);
    c_line(0.3765f, -0.41f, 0.3765f, -0.545f, 1.05f, 1.17f, 0.6f);
    c_line(-0.085f, -0.52f, -0.3765f, -0.52f, 1.15f, 1.32f, 0.7f);
    c_line(0.085f, -0.52f, 0.3765f, -0.52f, 1.15f, 1.32f, 0.7f);
    c_head(-0.3765f, -0.52f, -1, 0, 1.3f, 0.7f);
    c_head(0.3765f, -0.52f, 1, 0, 1.3f, 0.7f);
    c_text("0.753", -0.062f, -0.538f, 0.036f, 1.32f, 0.8f);
    /* the cube's height, to its left */
    c_line(-0.42f, -0.215f, -0.6f, -0.215f, 1.15f, 1.27f, 0.6f);
    c_line(-0.42f, 0.215f, -0.6f, 0.215f, 1.2f, 1.32f, 0.6f);
    c_line(-0.57f, -0.04f, -0.57f, -0.215f, 1.3f, 1.45f, 0.7f);
    c_line(-0.57f, 0.04f, -0.57f, 0.215f, 1.3f, 1.45f, 0.7f);
    c_head(-0.57f, -0.215f, 0, -1, 1.43f, 0.7f);
    c_head(-0.57f, 0.215f, 0, 1, 1.43f, 0.7f);
    c_text("0.430", -0.632f, -0.018f, 0.036f, 1.45f, 0.8f);
    /* the ring's teeth and the gear's, called out */
    c_line(-0.5f, -0.33f, -0.313f, -0.146f, 1.35f, 1.5f, 0.7f);
    c_line(-0.5f, -0.33f, -0.62f, -0.33f, 1.5f, 1.58f, 0.7f);
    c_head(-0.313f, -0.146f, 0.7127f, 0.7013f, 1.48f, 0.7f);
    c_text("60T", -0.62f, -0.378f, 0.036f, 1.58f, 0.8f);
    c_line(0.52f, -0.36f, in_sat_x[0] + 0.05f, in_sat_y[0] - 0.05f, 1.5f, 1.63f, 0.7f);
    c_line(0.52f, -0.36f, 0.64f, -0.36f, 1.63f, 1.71f, 0.7f);
    c_head(in_sat_x[0] + 0.05f, in_sat_y[0] - 0.05f, -0.986f, 0.1665f, 1.61f, 0.7f);
    c_text("12T", 0.545f, -0.408f, 0.036f, 1.71f, 0.8f);
    /* the lines the letters stand between */
    c_line(-0.45f, 0.572f, 0.45f, 0.572f, 1.3f, 1.6f, 0.4f);
    c_line(-0.45f, 0.662f, 0.45f, 0.662f, 1.36f, 1.66f, 0.4f);
    /* marks in the sheet's corners */
    for (int i = 0; i < 4; i++) {
        f32 x = i & 1 ? 1.02f : -1.02f, y = i & 2 ? 0.8f : -0.56f, t0 = 0.25f + 0.12f * i;
        c_line(x - 0.04f, y, x + 0.04f, y, t0, t0 + 0.1f, 0.6f);
        c_line(x, y - 0.04f, x, y + 0.04f, t0 + 0.05f, t0 + 0.15f, 0.6f);
        c_arc(x, y, 0.022f, 0, IN_TAU, 14, t0 + 0.1f, t0 + 0.3f, 0.6f, 0);
    }
}

static void cand_prepare(void) { c_drafting(); }

/* a row of the sheet: paper, darker far off and at its edges, and its grid: 20 fine lines to the unit, every
 * fifth heavier; each as wide as the pixel is on the sheet there, fading out where they would run together */
static void c_sheet_row(f32 *row, int y) {
    const f32 *h = c_v.h;
    f32 h0 = h[0], h1 = h[1], h3 = h[3], h4 = h[4], h6 = h[6], h7 = h[7];   /* its own copies: the loop is done eight pixels at a time */
    f32 sy = y + 0.5f, nx0 = h[1] * sy + h[2], ny0 = h[4] * sy + h[5], w0 = h[7] * sy + h[8], lw = c_v.lw, k = c_v.k;
    f32 pr = c_v.paper.r, pg = c_v.paper.g, pb = c_v.paper.b, er = c_v.edge.r - pr, eg = c_v.edge.g - pg, eb = c_v.edge.b - pb;
    f32 ir = c_v.ink.r, ig = c_v.ink.g, ib = c_v.ink.b;
    if (h1 == 0 && h3 == 0 && h6 == 0 && h7 == 0) {  /* from straight above (and so to the end): a pixel is the same size
                                                      * everywhere, the lines across are the row's own - no division */
        f32 iw = 1 / h[8], vis = in_sat(h[8] * 5.5f - 0.25f), Y = ny0 * iw, fx = in_abs(h0) * iw, fy = in_abs(h4) * iw;
        f32 v = Y * 20 + 4096, v4 = Y * 4 + 1024, ka = 0.05f / fx, kc = 0.25f / fx;
        v -= (f32)(i32)(v + 0.5f);
        v4 -= (f32)(i32)(v4 + 0.5f);
        f32 gy = 0.07f * in_sat(0.5f + lw - in_abs(v) * 0.05f / fy) * in_sat(2 - 120 * fy) +
                 0.17f * in_sat(0.5f + 1.3f * lw - in_abs(v4) * 0.25f / fy) * in_sat(2 - 24 * fy);
        f32 fa = 0.07f * in_sat(2 - 120 * fx), fc = 0.17f * in_sat(2 - 24 * fx), X0 = (h0 * 0.5f + nx0) * iw, dX = h0 * iw, Y2 = Y * Y;
        for (int x = 0; x < ik_w; x++) {
            f32 X = X0 + dX * (f32)x, u = X * 20 + 4096, u4 = X * 4 + 1024;
            u -= (f32)(i32)(u + 0.5f);
            u4 -= (f32)(i32)(u4 + 0.5f);
            f32 a = 0.5f + lw - (u < 0 ? -u : u) * ka, c = 0.5f + 1.3f * lw - (u4 < 0 ? -u4 : u4) * kc;
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            c = c < 0 ? 0 : c > 1 ? 1 : c;
            f32 g = (a * fa + c * fc + gy) * k, far = (X * X + Y2) * 0.3f;
            far = far > 1 ? 1 : far;
            row[x * 3] = (pr + er * far + ir * g) * vis;
            row[x * 3 + 1] = (pg + eg * far + ig * g) * vis;
            row[x * 3 + 2] = (pb + eb * far + ib * g) * vis;
        }
        return;
    }
    for (int x = 0; x < ik_w; x++) {
        f32 sx = (f32)x + 0.5f, w = h6 * sx + w0;
        f32 vis = w * 5.5f - 0.25f;                  /* w is 1 / depth: the far sheet goes dark */
        vis = vis < 0 ? 0 : vis > 1 ? 1 : vis;
        f32 iw = 1 / (w > 1e-3f ? w : 1e-3f), X = (h0 * sx + nx0) * iw, Y = (h3 * sx + ny0) * iw;
        f32 ax = h0 - X * h6, bx = h1 - X * h7, ay = h3 - Y * h6, by = h4 - Y * h7;
        f32 fx = ((ax < 0 ? -ax : ax) + (bx < 0 ? -bx : bx)) * iw + 1e-9f, fy = ((ay < 0 ? -ay : ay) + (by < 0 ? -by : by)) * iw + 1e-9f;
        f32 ifx = 1 / fx, ify = 1 / fy;
        f32 u = X * 20 + 4096, v = Y * 20 + 4096, u4 = X * 4 + 1024, v4 = Y * 4 + 1024;
        u -= (f32)(i32)(u + 0.5f); v -= (f32)(i32)(v + 0.5f); u4 -= (f32)(i32)(u4 + 0.5f); v4 -= (f32)(i32)(v4 + 0.5f);
        f32 a = 0.5f + lw - (u < 0 ? -u : u) * ifx * 0.05f, b = 0.5f + lw - (v < 0 ? -v : v) * ify * 0.05f;
        f32 c = 0.5f + 1.3f * lw - (u4 < 0 ? -u4 : u4) * ifx * 0.25f, d = 0.5f + 1.3f * lw - (v4 < 0 ? -v4 : v4) * ify * 0.25f;
        f32 fa = 2 - 120 * fx, fb = 2 - 120 * fy, fc = 2 - 24 * fx, fd = 2 - 24 * fy;
        a = a < 0 ? 0 : a > 1 ? 1 : a; b = b < 0 ? 0 : b > 1 ? 1 : b; c = c < 0 ? 0 : c > 1 ? 1 : c; d = d < 0 ? 0 : d > 1 ? 1 : d;
        fa = fa < 0 ? 0 : fa > 1 ? 1 : fa; fb = fb < 0 ? 0 : fb > 1 ? 1 : fb; fc = fc < 0 ? 0 : fc > 1 ? 1 : fc; fd = fd < 0 ? 0 : fd > 1 ? 1 : fd;
        f32 g = (0.07f * (a * fa + b * fb) + 0.17f * (c * fc + d * fd)) * k;
        f32 far = (X * X + Y * Y) * 0.3f;
        far = far > 1 ? 1 : far;
        row[x * 3] = (pr + er * far + ir * g) * vis;
        row[x * 3 + 1] = (pg + eg * far + ig * g) * vis;
        row[x * 3 + 2] = (pb + eb * far + ib * g) * vis;
    }
}

static int c_at(f32 X, f32 Y, f32 *sx, f32 *sy, f32 *depth) {   /* a point of the sheet on the screen */
    const f32 *a = c_v.a;
    f32 w = a[6] * X + a[7] * Y + a[8];
    if (w < 0.08f) return 0;
    *sx = (a[0] * X + a[1] * Y + a[2]) / w;
    *sy = (a[3] * X + a[4] * Y + a[5]) / w;
    *depth = w;
    return 1;
}

static void cand_frame(f32 t) {
    f32 px = in_max(1, ik_U / 520);
    f32 e = in_smooth(0.15f, 2.4f, t), ap = 1 - e;   /* low and close .. straight above */
    f32 el = 1.0f * ap, yaw = -0.5f * ap, D = 3.2f - 1.6f * ap, tx = -0.1f * ap, ty = 0.14f * ap;
    f32 live = t - C_LIVE, alive = in_smooth(C_LIVE, C_LIVE + 0.6f, t);
    IkCam c;
    ik_cam(&c, tx + D * in_sin(yaw) * in_cos(el), ty + D * in_sin(el), D * in_cos(yaw) * in_cos(el), tx, ty, 0, 0.12f * ap,
           3.2f * ik_U, ik_cx, ik_cy);
    ik_cam_sheet(&c, c_v.a);
    ik_inv3(c_v.a, c_v.h);
    c_v.lw = in_max(0.1f, 0.35f * px - 0.25f);
    c_v.k = 1 - 0.45f * alive;
    c_v.paper = in_hex(0x0C2F66);
    c_v.edge = in_hex(0x050F26);
    c_v.ink = in_hex(0xD6ECFF);
    ik_fade = in_smooth(0, 0.35f, t) * (1 - in_smooth(4.32f, 4.68f, t));

    /* the strokes, as far as the pen has come; the drafting fades back once the machine is real */
    f32 dim = 1 - 0.72f * alive, x0, y0, x1, y1, d0, d1;
    for (int i = 0; i < c_n; i++) {
        const CStroke *s = &c_st[i];
        if (t <= s->t0) continue;
        f32 p = in_sat((t - s->t0) / (s->t1 - s->t0));
        if (!c_at(s->x0, s->y0, &x0, &y0, &d0) || !c_at(s->x0 + (s->x1 - s->x0) * p, s->y0 + (s->y1 - s->y0) * p, &x1, &y1, &d1)) continue;
        f32 k = s->k * dim * in_sat(5.5f / d0 - 0.25f);
        ik_seg(0, x0, y0, x1, y1, 0.6f * px, 2.5f * px, c_v.ink, 0.95f * k, 0.1f * k);
        if (p < 1) ik_dot(1, x1, y1, 1.2f * px, 7 * px, IN_WHITE, 1.4f, 0.55f);     /* the pen's point */
    }

    /* the machine and the words: outlines first, drawn on as the strokes are */
    IkMark *m = &c_mark;
    ik_mark_rest(m);
    ik_mark_through(m, c_v.a);
    m->on = t > 0.45f;                               /* nothing of it is drawn before */
    m->line = 1;
    m->lw = in_max(0.15f, 0.4f * px - 0.2f);
    m->ink = c_v.ink;
    m->wave = live < 0 ? 0 : live < 0.62f ? 1.0f * live / 0.62f : 1e9f;   /* solid from the middle out */
    m->light = 0.5f * alive;
    m->fine = in_smooth(0.5f, 1.25f, t);
    m->dial = in_smooth(0.7f, 1.5f, t);
    m->ra = t > 0.9f;
    m->rsweep = in_sat((t - 0.9f) / 0.8f);
    for (int i = 0; i < 2; i++) m->gg[i] = t < 1.35f + 0.12f * i ? 0 : in_back((t - 1.35f - 0.12f * i) / 0.3f);
    for (int i = 0; i < 3; i++) m->ca[i] = in_smooth(1.0f + 0.2f * i, 1.25f + 0.2f * i, t);
    ik_mark_turn(m, 0.45f * ik_ramp(C_LIVE + 0.1f, C_LIVE + 0.8f, t));     /* and it starts to turn */
    m->turn = 0.9f * ik_ramp(C_LIVE, C_LIVE + 0.5f, t);
    m->flash = live < 0 ? 0 : 0.7f * audio_exp(-live / 0.2f);
    m->wipe = -0.5f + (t - 1.45f) / 0.75f;          /* the words, plotted from left to right */
    if (m->wipe > 0.5f) m->wipe = 1e9f;
    m->shine = (live - 0.75f) / 0.5f;
    m->shade = 0.3f * alive;

    /* the pen at the scales, the ring and the words; the ring of light the change rides on */
    f32 sx, sy, dp;
    for (int i = 0; i < 3; i++) {
        f32 prog = i == 0 ? m->dial : i == 1 ? m->rsweep : m->fine, R = i == 0 ? 0.3765f : i == 1 ? 0.34f : 0.2665f;
        f32 a = (i == 2 ? -prog : prog) * IN_TAU - IN_TAU / 4;
        if (prog > 0 && prog < 1 && c_at(R * in_cos(a), R * in_sin(a), &sx, &sy, &dp)) ik_dot(1, sx, sy, 1.2f * px, 7 * px, IN_WHITE, 1.4f, 0.55f);
    }
    if (m->wipe < 0.5f && m->wipe > -0.5f) {
        if (c_at(m->wipe, 0.555f, &x0, &y0, &d0) && c_at(m->wipe, 0.68f, &x1, &y1, &d1)) ik_seg(1, x0, y0, x1, y1, 0.6f * px, 5 * px, c_v.ink, 0.8f, 0.3f);
        if (c_at(m->wipe, 0.617f, &sx, &sy, &dp)) ik_dot(1, sx, sy, 1.2f * px, 8 * px, IN_WHITE, 1.4f, 0.6f);
    }
    if (live > 0 && live < 0.75f) {
        f32 R = 1.0f * live / 0.62f, a = 1.3f * in_sq(1 - live / 0.75f), lx = 0, ly = 0;
        for (int j = 0; j <= 72; j++) {
            f32 an = j * (IN_TAU / 72);
            if (!c_at(R * in_cos(an), R * in_sin(an), &sx, &sy, &dp)) continue;
            if (j) ik_seg(1, lx, ly, sx, sy, 1.0f * px, 14 * px, IN_CORE, 0.9f * a, 0.45f * a);
            lx = sx; ly = sy;
        }
    }
}

static void cand_row(f32 *row, int y) {
    c_sheet_row(row, y);
    ik_prims_row(row, y, 0);
    ik_mark_row(&c_mark, row, y);
    ik_prims_row(row, y, 1);
}

/* The pen on the paper, stroke after stroke, over a quiet hum; then a swell and a warm chord as it comes alive. */
static Sound *cand_sound(void) {
    static const f32 chord[4][3] = {{392.0f, 0.5f, 0.75f}, {587.33f, 0.36f, 0.6f}, {783.99f, 0.24f, 0.45f}, {987.77f, 0.14f, 0.35f}};
    Sound *s = sound_new(CAND_STEPS / 60.0f), *p;
    for (u32 i = 0; i < 22; i++) {                   /* the pen: short scratches, no two alike */
        f32 len = 0.07f + 0.1f * ik_rnd(i, 31);
        p = sound_new(len);
        synth_tone(p, 0, 0, 0, 0, WAVE_NOISE, 1);
        synth_bandpass(p, 2200 + 1800 * ik_rnd(i, 32), 1.4f);
        synth_adsr(p, 0.01f, len * 0.5f, 0.4f, len * 0.4f);
        synth_add(s, p, 0.12f + i * 0.098f + 0.03f * ik_rnd(i, 33), 0.1f + 0.1f * ik_rnd(i, 34));
        sound_free(p);
    }
    p = sound_new(C_LIVE + 0.5f);                    /* the hum, swelling into the change */
    synth_tone(p, 0, 0, 98, 98, WAVE_SINE, 0.6f);
    synth_tone(p, 0, 0, 147, 147.5f, WAVE_SINE, 0.25f);
    synth_tone(p, 0, 0, 196, 196, WAVE_TRIANGLE, 0.1f);
    synth_adsr(p, C_LIVE, 0.45f, 0, 0.01f);
    synth_adsr(p, C_LIVE, 0.45f, 0, 0.01f);
    synth_add(s, p, 0, 0.5f);
    sound_free(p);
    ik_air(s, C_LIVE - 0.5f, 0.55f, 0.5f, 900, 0.8f, 0, 0.3f);
    ik_thump(s, C_LIVE - 0.01f, 100, 42, 0.6f);
    ik_bell(s, C_LIVE + 0.03f, chord, 4, 2.0f, 0.21f, 0.55f);
    synth_normalize(s, 0.85f);
    synth_adsr(s, 0.002f, 0, 1, 0.45f);
    return s;
}

/* ---------------------------------------------------------------- the three calls */

static int in_step, in_on;
static Sound *in_snd;

void intro_start(void) {
    in_step = 0;
    in_on = 1;
    if (!tough_intro_sound) return;                  /* the game wants it silent */
    if (!in_snd) in_snd = cand_sound();
    snd_play(in_snd, 0.5f, 0, 1, 0);
}

int intro_update(void) {
    if (!in_on) return 0;
    if (++in_step < CAND_STEPS) return 1;
    in_on = 0;                                       /* over: nothing of it stays */
    ik_end();
    if (in_snd) sound_free(in_snd);
    in_snd = 0;
    return 0;
}

void intro_draw(void) {
    if (!in_on) { gfx_clear(0); return; }
    if (gfx_w != ik_w || gfx_h != ik_h) ik_prepare(gfx_w, gfx_h);
    f32 t = ((f32)(in_step - 1) + (f32)tough_alpha / FX) * (1.0f / 60);
    ik_render(t < 0 ? 0 : t);
    gfx_blit(ik_px, ik_w, ik_h, 0, 0);
}
