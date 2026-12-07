/* The shapes, the letters, the colours and the cube of Tough's intro, taken as they were in the engine's first
 * intro (engine/intro.c before the Blueprint, its lines 21 to 348), so that a candidate chosen from this folder
 * moves into that file with the names it already uses. Not to be edited here. */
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
