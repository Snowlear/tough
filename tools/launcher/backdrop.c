/* Tough Launcher's backdrop: the icon's machine seen big behind the window - blue and violet smoke, a vortex
 * of light, brass clockwork at the right - drawn on the CPU into a picture of the window's size, and panes of
 * dark glass laid over it where the window's parts are. It needs only the engine (tough.h), so a launcher on
 * any system takes this file as it is. What it should look like, and why: tools/launcher/DESIGN.md.
 *
 *   backdrop_init()                    once, before the rest (and before any thread draws)
 *   backdrop_rows(px, w, h, y0, y1)    the picture's rows y0..y1-1 (a band each, on several threads)
 *   backdrop_glass(out, w, h, src, sw, sh, panes, n)   the picture with the panes over it, ready for gfx_blit
 *
 * Shapes are drawn as in make_icon.py (the icon): from each pixel's distance to them, so the edges are
 * smooth; the machine's sizes are the icon's, in its units (the icon is 1 across), scaled by BD_SCALE. */

typedef struct { int x, y, w, h, r; u32 color; int alpha; } Pane;   /* a rounded rectangle of glass; alpha 0..255 */

#define BD_TAU 6.28318531f
#define BD_SCALE 1.3f                                /* an icon unit, in window heights */

typedef struct { f32 r, g, b; } Rgb;

static Rgb bd_hex(u32 v) { Rgb c = {((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f}; return c; }
static Rgb bd_mix(Rgb a, Rgb b, f32 t) { Rgb c = {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; return c; }
static Rgb bd_add(Rgb a, Rgb l, f32 k) { Rgb c = {a.r + l.r * k, a.g + l.g * k, a.b + l.b * k}; return c; }
static f32 bd_sat(f32 v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static f32 bd_min(f32 a, f32 b) { return a < b ? a : b; }
static f32 bd_max(f32 a, f32 b) { return a > b ? a : b; }
static f32 bd_abs(f32 a) { return a < 0 ? -a : a; }
static f32 bd_sin(f32 x) { return audio_sin(x); }
static f32 bd_cos(f32 x) { return audio_sin(x + 1.57079633f); }
static f32 bd_len(f32 x, f32 y) { return tough_sqrtf(x * x + y * y); }
static f32 bd_round(f32 v) { return (f32)(i64)(v < 0 ? v - 0.5f : v + 0.5f); }
static f32 bd_angle(f32 y, f32 x) { return (f32)fatan2_fine((i64)(y * 1048576), (i64)(x * 1048576)) * (BD_TAU / 262144); }

static f32 bd_ln(f32 x) {                            /* natural log, to a few parts in a thousand */
    union { f32 f; u32 i; } v = {x};
    f32 e = (f32)(i32)((v.i >> 23) & 255) - 127;
    v.i = (v.i & 0x7FFFFF) | 0x3F800000;             /* the mantissa, 1..2 */
    f32 m = v.f;
    return (e + (-0.34484843f * m + 2.02466578f) * m - 1.67487759f) * 0.69314718f;
}

static f32 bd_pow(f32 v, int n) {
    f32 r = 1;
    for (; n; n >>= 1, v *= v)
        if (n & 1) r *= v;
    return r;
}

static Rgb bd_ink(Rgb col, f32 d, Rgb color, f32 aa, f32 alpha) {
    f32 a = bd_sat(0.5f - d / aa) * alpha;
    return a > 0 ? bd_mix(col, color, a) : col;
}

/* ---------------------------------------------------------------- shapes, as distances (the icon's) */

static f32 bd_round_rect(f32 x, f32 y, f32 hw, f32 hh, f32 r) {
    f32 qx = bd_abs(x) - hw + r, qy = bd_abs(y) - hh + r;
    return bd_len(bd_max(qx, 0), bd_max(qy, 0)) + bd_min(bd_max(qx, qy), 0) - r;
}

/* gear teeth round a circle: n of them from root out to tip, the first at angle phase, a little tapered */
static f32 bd_teeth(f32 r, f32 th, int n, f32 root, f32 tip, f32 phase) {
    f32 step = BD_TAU / n, a = th - phase;
    a -= bd_round(a / step) * step;
    f32 tx = r * bd_cos(a), ty = r * bd_sin(a), mid = (root + tip) / 2, half = (tip - root) / 2;
    f32 w = step * mid * 0.25f * (1.15f - 0.3f * bd_sat((tx - root) / (tip - root)));
    return bd_round_rect(tx - mid, ty, half, w, bd_min(w, half) * 0.35f);
}

/* a whole gear: n teeth on pitch radius rp, h tall; a hole, a hub, a rim, spokes */
static f32 bd_gear(f32 lx, f32 ly, int n, f32 rp, f32 h, f32 phase, f32 hole, f32 hub, f32 rim, int spokes) {
    f32 r = bd_len(lx, ly), th = bd_angle(ly, lx);
    f32 d = bd_min(r - (rp - h * 0.5f), bd_teeth(r, th, n, rp - h * 0.6f, rp + h * 0.5f, phase));
    d = bd_max(d, hole - r);
    f32 step = BD_TAU / spokes, a = th - phase - step / 2;
    a -= bd_round(a / step) * step;
    f32 spoke = bd_abs(r * bd_sin(a)) - 0.0055f;
    return bd_max(d, -bd_max(bd_max(hub - r, r - rim), -spoke));
}

/* ---------------------------------------------------------------- the colours (the icon's) */

#define BD_RING_IN 0.292f
#define BD_RING_ROOT 0.318f
#define BD_RING_PITCH 0.327f
#define BD_RING_H 0.019f
#define BD_SAT_PITCH (BD_RING_PITCH * 12 / 60)       /* 12 teeth to the ring's 60, the same size: they mesh */

static Rgb BG_IN, BG_OUT, GLOW, CORE, CYAN, VIOLET, AMBER, BRASS_D, BRASS_L, BRASS_HI, STEEL, WHITE;
static f32 sat_x[2], sat_y[2], sat_phase[2];

static void backdrop_init(void) {
    BG_IN = bd_hex(0x0D1730); BG_OUT = bd_hex(0x05070D);
    GLOW = bd_hex(0x3F86FF); CORE = bd_hex(0xBFE3FF);
    CYAN = bd_hex(0x4CC9FF); VIOLET = bd_hex(0x7A5CFF); AMBER = bd_hex(0xFFB25C);
    BRASS_D = bd_hex(0x6B4E22); BRASS_L = bd_hex(0xC9A257); BRASS_HI = bd_hex(0xFFE6A8);
    STEEL = bd_hex(0x9DB6DD); WHITE = bd_hex(0xFFFFFF);
    /* two gears meshing with the ring on its left, towards the window's middle; the ring has a gap where a
     * gear's tooth comes in (its teeth every 6 degrees, these angles between two) */
    for (int i = 0; i < 2; i++) {
        f32 a = (i ? 141.0f : -141.0f) * (BD_TAU / 360), dist = BD_RING_PITCH + BD_SAT_PITCH;
        sat_x[i] = dist * bd_cos(a);
        sat_y[i] = dist * bd_sin(a);
        sat_phase[i] = a + BD_TAU / 2;
    }
}

/* brass lit from the top left; t across the part, 0..1, a bright band along its middle */
static Rgb bd_brass(f32 th, f32 t) {
    f32 light = 0.5f + 0.5f * bd_cos(th + 2.356f);
    Rgb base = bd_mix(BRASS_D, BRASS_L, 0.2f + 0.75f * light);
    f32 band = 1 - bd_abs(2 * t - 1);
    return bd_mix(base, BRASS_HI, 0.45f * band * band * light);
}

static void bd_hash(int i, int j, f32 *a, f32 *b) {
    u32 h = (u32)i * 374761393u + (u32)j * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    *a = (h & 0xFFFF) / 65535.0f;
    *b = ((h >> 16) & 0xFFFF) / 65535.0f;
}

/* ---------------------------------------------------------------- the machine, in icon units round its middle */

static Rgb bd_machine(Rgb col, f32 x, f32 y, f32 aa) {
    f32 r = bd_len(x, y), th = bd_angle(y, x), lr = bd_ln(bd_max(r, 1e-3f));
    /* the vortex: threads of light turning into the depth */
    f32 fall = bd_sat((r - 0.05f) / 0.12f) * bd_sat((0.75f - r) / 0.4f);
    if (fall > 0) {
        f32 s1 = 0.5f + 0.5f * bd_sin(th * 3 + lr * 7.5f);
        f32 s2 = 0.5f + 0.5f * bd_sin(th * 5 - lr * 11.0f + 1.7f);
        f32 s3 = 0.5f + 0.5f * bd_sin(th * 11 + lr * 19.0f + 0.6f);
        f32 s4 = 0.5f + 0.5f * bd_sin(th * 2 - lr * 4.0f + 2.4f);
        col = bd_add(col, CYAN, fall * (0.42f * bd_pow(s1, 4) + 0.2f * bd_pow(s3, 8)) * (0.6f + 0.4f * s4));
        col = bd_add(col, VIOLET, fall * 0.34f * bd_pow(s2, 5));
        col = bd_add(col, AMBER, fall * 0.12f * bd_pow(s4 * s1, 10));
    }
    if (r < 0.42f) col = bd_add(col, CORE, 0.10f * bd_pow(0.5f + 0.5f * bd_sin(th * 36), 16) * (1 - r / 0.42f));   /* rays */
    if (r < 0.36f) { f32 g = 1 - r / 0.36f; col = bd_add(col, GLOW, 0.6f * g * g * tough_sqrtf(g)); }
    if (r < 0.2f) { f32 g = 1 - r / 0.2f; col = bd_add(col, CORE, 0.4f * g * g); }

    /* two orbits crossing behind, bearings riding on them */
    for (int k = 0; k < 2; k++) {
        f32 tilt = (k ? -28.0f : 28.0f) * (BD_TAU / 360), c = bd_cos(tilt), s = bd_sin(tilt);
        f32 ea = 0.425f, eb = 0.128f, ex = x * c + y * s, ey = -x * s + y * c;
        f32 f = (ex / ea) * (ex / ea) + (ey / eb) * (ey / eb) - 1;
        f32 g = bd_len(2 * ex / (ea * ea), 2 * ey / (eb * eb));
        f32 d = bd_abs(f / g);
        if (d < 0.02f) {
            col = bd_ink(col, d - 0.0016f, bd_mix(CYAN, WHITE, 0.4f), aa, 0.75f);
            f32 q = bd_sat(1 - d / 0.012f);
            col = bd_add(col, CYAN, 0.25f * q * q);
        }
        for (int b = 0; b < 3; b++) {
            f32 t = tilt * 3 + b * BD_TAU / 3, bx = ea * bd_cos(t), by = eb * bd_sin(t);
            if (bd_abs(ex - bx) > 0.012f || bd_abs(ey - by) > 0.012f) continue;
            f32 dd = bd_len(ex - bx, ey - by);
            col = bd_ink(col, dd - 0.0075f, STEEL, aa, 1);
            col = bd_ink(col, dd - 0.003f, WHITE, aa, 1);
        }
    }

    /* the fine scale: 120 marks, longer every 10 */
    if (r > 0.244f && r < 0.272f) {
        f32 step = BD_TAU / 120, a = th - bd_round(th / step) * step;
        f32 inner = ((i64)bd_round(th / step) % 10 == 0) ? 0.247f : 0.255f;
        col = bd_ink(col, bd_max(bd_max(bd_abs(r * bd_sin(a)) - 0.0011f, inner - r), r - 0.265f), STEEL, aa, 0.9f);
        col = bd_ink(col, bd_abs(r - 0.2665f) - 0.0012f, STEEL, aa, 1);
    }

    /* the toothed ring, its lightening holes, a turned groove */
    if (r > BD_RING_IN - 0.01f && r < BD_RING_PITCH + BD_RING_H) {
        f32 d = bd_max(bd_min(r - BD_RING_ROOT, bd_teeth(r, th, 60, BD_RING_ROOT - 0.004f, BD_RING_PITCH + BD_RING_H * 0.5f, 0)),
                       BD_RING_IN - r);
        f32 hs = BD_TAU / 12, ha = th - hs / 2;
        ha -= bd_round(ha / hs) * hs;
        d = bd_max(d, -(bd_len(r * bd_cos(ha) - 0.305f, r * bd_sin(ha)) - 0.0078f));
        f32 a = bd_sat(0.5f - d / aa);
        if (a > 0) {
            Rgb c = bd_brass(th, bd_sat((r - BD_RING_IN) / (BD_RING_PITCH + BD_RING_H * 0.5f - BD_RING_IN)));
            c = bd_mix(c, BRASS_HI, 0.5f * bd_sat(1 + d / 0.0025f) * bd_sat(0.5f + 0.5f * bd_cos(th + 2.356f)));   /* bevel */
            col = bd_mix(col, c, a);
        }
        col = bd_ink(col, bd_abs(r - 0.2985f) - 0.0009f, BRASS_D, aa, 0.6f);
    }

    /* the dial: 60 marks, longer every 5, and its thin ring */
    if (r > 0.335f && r < 0.39f) {
        f32 step = BD_TAU / 60, a = th - bd_round(th / step) * step;
        int major = (i64)bd_round(th / step) % 5 == 0;
        f32 d = bd_max(bd_max(bd_abs(r * bd_sin(a)) - (major ? 0.0024f : 0.0013f), (major ? 0.343f : 0.354f) - r), r - 0.369f);
        col = bd_ink(col, d, bd_brass(th, 0.5f), aa, 1);
        col = bd_ink(col, bd_max(bd_abs(r - 0.3765f) - 0.0035f, 0), bd_brass(th, bd_sat((r - 0.373f) / 0.007f)), aa, 1);
    }

    /* the two gears meshing with the ring */
    for (int i = 0; i < 2; i++) {
        f32 lx = x - sat_x[i], ly = y - sat_y[i];
        if (bd_abs(lx) > 0.09f || bd_abs(ly) > 0.09f) continue;
        f32 d = bd_gear(lx, ly, 12, BD_SAT_PITCH, BD_RING_H, sat_phase[i], 0.011f, 0.024f, 0.045f, 5);
        f32 a = bd_sat(0.5f - d / aa);
        if (a > 0) {
            f32 lt = bd_angle(ly, lx), rr = bd_len(lx, ly);
            Rgb c = bd_brass(lt, bd_sat(rr / (BD_SAT_PITCH + BD_RING_H * 0.5f)));
            c = bd_mix(c, BRASS_HI, 0.5f * bd_sat(1 + d / 0.0022f) * bd_sat(0.5f + 0.5f * bd_cos(lt + 2.356f)));
            col = bd_mix(col, c, a);
            col = bd_ink(col, bd_abs(rr - 0.017f) - 0.0008f, BRASS_D, aa, 0.7f * a);
        }
    }
    return col;
}

/* ---------------------------------------------------------------- the picture */

static u32 bd_pack(Rgb c) {
    u32 r = (u32)(bd_sat(c.r) * 255 + 0.5f), g = (u32)(bd_sat(c.g) * 255 + 0.5f), b = (u32)(bd_sat(c.b) * 255 + 0.5f);
    return 0xFF000000u | r << 16 | g << 8 | b;
}

/* where the machine's middle is, in window heights: at the right, its far side past the window's edge */
static void bd_place(int w, int h, f32 *cx, f32 *cy) {
    *cx = (f32)w / h - 0.36f;
    if (*cx < 0.5f) *cx = 0.5f;
    *cy = 0.58f;
}

static void backdrop_rows(u32 *px, int w, int h, int y0, int y1) {
    f32 H = (f32)h, cx, cy;
    bd_place(w, h, &cx, &cy);
    f32 aa = 1 / (H * BD_SCALE);                     /* a pixel, in icon units */
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < w; x++) {
            f32 X = (x + 0.5f) / H, Y = (y + 0.5f) / H, dc = bd_len(X - cx, Y - cy);
            Rgb col = bd_mix(BG_IN, BG_OUT, tough_sqrtf(bd_sat(dc / 1.15f)));
            /* smoke drifting across the whole window, thicker near the machine */
            f32 q1 = bd_sin(X * 2.7f + 1.3f * bd_sin(Y * 2.1f + 0.7f));
            f32 q2 = bd_sin(Y * 3.9f - 1.1f * q1 + 1.6f * bd_sin(X * 1.7f + 2.2f));
            f32 s1 = 0.5f + 0.5f * bd_sin(X * 1.9f + Y * 1.2f + 1.8f * q2);
            f32 s2 = 0.5f + 0.5f * bd_sin(X * 4.3f - Y * 3.1f + 1.5f * q1 + 0.9f);
            f32 hue = 0.5f + 0.5f * bd_sin(X * 1.1f - Y * 0.8f + 0.5f);
            f32 thick = 0.35f + 0.65f * bd_sat(1 - dc / 1.3f);
            col = bd_add(col, bd_mix(VIOLET, CYAN, hue), 0.11f * thick * (0.7f * bd_pow(s1, 5) + 0.35f * bd_pow(s2, 9)));
            /* the machine, half as bright as on the icon: it stays behind */
            Rgb m = bd_machine(col, (X - cx) / BD_SCALE, (Y - cy) / BD_SCALE, aa);
            col = bd_mix(col, m, 0.55f);
            /* sparks, one at most in each little square */
            f32 gx = X / 0.021f, gy = Y / 0.021f, ha, hb;
            int ix = (int)gx, iy = (int)gy;
            bd_hash(ix, iy, &ha, &hb);
            if (ha < 0.4f) {
                f32 dd = bd_len(gx - ix - 0.15f - 0.7f * hb, gy - iy - 0.15f - 0.7f * ha) * 0.021f * H;   /* in pixels */
                f32 k = 0.45f * bd_sat(1 - dd / (0.0016f * H)) + 0.12f * bd_pow(bd_sat(1 - dd / (0.006f * H)), 2);
                if (k > 0) col = bd_add(col, bd_mix(CYAN, WHITE, hb), k * (0.4f + ha));
            }
            px[y * w + x] = bd_pack(col);
        }
}

/* ---------------------------------------------------------------- the glass */

static void backdrop_glass(u32 *out, int w, int h, const u32 *src, int sw, int sh, const Pane *p, int n) {
    for (int y = 0; y < h; y++) {                    /* the picture; one of another size is laid from the right */
        u32 *o = out + y * w;
        if (!src) { for (int x = 0; x < w; x++) o[x] = 0xFF070A12; continue; }
        const u32 *s = src + (y < sh ? y : sh - 1) * sw;
        if (sw == w) { mem_copy(o, s, (usize)w * 4); continue; }
        for (int x = 0; x < w; x++) {
            int sx = sw - w + x;
            o[x] = s[sx < 0 ? 0 : sx];
        }
    }
    for (int i = 0; i < n; i++) {
        const Pane *g = &p[i];
        int x0 = g->x < 0 ? 0 : g->x, x1 = g->x + g->w > w ? w : g->x + g->w;
        int y0 = g->y < 0 ? 0 : g->y, y1 = g->y + g->h > h ? h : g->y + g->h;
        u32 cr = (g->color >> 16) & 255, cg = (g->color >> 8) & 255, cb = g->color & 255;
        f32 r = (f32)g->r, hw = g->w * 0.5f, hh = g->h * 0.5f, mx = g->x + hw, my = g->y + hh;
        for (int y = y0; y < y1; y++) {
            u32 *o = out + y * w;
            int corner_row = y < g->y + g->r || y >= g->y + g->h - g->r;
            for (int x = x0; x < x1; x++) {
                u32 a = (u32)g->alpha;
                if (corner_row && (x < g->x + g->r || x >= g->x + g->w - g->r)) {
                    f32 d = bd_round_rect(x + 0.5f - mx, y + 0.5f - my, hw, hh, r);
                    a = (u32)(a * bd_sat(0.5f - d) + 0.5f);
                    if (!a) continue;
                }
                u32 v = o[x], ia = 255 - a;
                o[x] = 0xFF000000u | ((((v >> 16) & 255) * ia + cr * a) / 255) << 16 |
                       ((((v >> 8) & 255) * ia + cg * a) / 255) << 8 | (((v & 255) * ia + cb * a) / 255);
            }
        }
    }
}
