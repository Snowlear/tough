/* Candidate C - Blueprint. The engine's intro since 2026-12-07: engine/intro.c's third part is this file, so a
 * change made here is made there too.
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
#define CAND_NAME "BLUEPRINT"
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
