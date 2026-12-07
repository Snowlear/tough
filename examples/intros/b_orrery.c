/* Candidate B - Orrery.
 * Seen from far off and from the side: six orbits round a light, each tilted its own way and turning about it
 * like the rings of an armillary sphere, a body riding on each with its trail; stars behind at many depths, a
 * chart's graticule and the lines between stars. The eye sweeps round and in; the orbits fall into one plane
 * and, face on, become the machine's own circles - the dial ticks on along them, the brass ring closes over the
 * inner two, the gears drop in, the cube locks in the middle. The outer orbits stay, faint, their bodies going
 * round the words.
 *
 * How: everything before the machine is points of space put through an eye (ik_cam) and joined by lines of
 * light; the nearer half of an orbit is drawn brighter and wider than the far half, the stars slide past each
 * other as the eye moves: that is all the depth there is. */
#define CAND_NAME "ORRERY"
#define CAND_STEPS 282                               /* 4.7 seconds */
#define B_LOCK 2.85f                                 /* the cube's faces meet */
#define B_RINGS 6
#define B_STARS 460
#define B_LINKS 56

static const f32 b_rad[B_RINGS] = {0.2665f, 0.3765f, 0.47f, 0.585f, 0.72f, 0.9f};
static const f32 b_inc[B_RINGS] = {1.25f, -0.95f, 0.75f, -1.1f, 0.9f, -0.62f};      /* how tilted each starts, radians */
static const f32 b_node[B_RINGS] = {0.3f, 1.7f, 2.9f, 4.1f, 5.0f, 0.9f};            /* about which line of its plane */
static const f32 b_prec[B_RINGS] = {1.9f, -1.5f, 1.2f, -1.0f, 0.8f, -0.6f};         /* that line's turning, radians a second */
static const f32 b_spin[B_RINGS] = {2.6f, -2.0f, 1.5f, -1.2f, 0.9f, 0.7f};          /* its body's */
static const f32 b_from[B_RINGS] = {0.5f, 2.2f, 4.0f, 1.2f, 5.4f, 3.1f};
static f32 b_star[B_STARS][5];                       /* where; how bright; its tint */
static u16 b_link[B_LINKS][2];
static int b_nlink, b_made;
static IkMark b_mark;
static f32 b_bgk;

static void b_sky(void) {
    for (u32 i = 0; i < B_STARS; i++) {
        int near = i >= B_STARS - 30;                /* the last few float in front of the machine: dust near the eye */
        b_star[i][0] = (ik_rnd(i, 11) - 0.5f) * (near ? 5 : 20);
        b_star[i][1] = (ik_rnd(i, 12) - 0.5f) * (near ? 4 : 15);
        b_star[i][2] = near ? 0.6f + 2.0f * ik_rnd(i, 13) : -2.5f - 8 * ik_rnd(i, 13);
        f32 b = ik_rnd(i, 14);
        b_star[i][3] = 0.22f + 0.78f * b * b;
        b_star[i][4] = ik_rnd(i, 15);
    }
    for (int i = 0; i < 150 && b_nlink < B_LINKS; i++) {   /* a line from a star to its nearest, where that is near */
        int best = -1;
        f32 bd = 1.3f;
        for (int j = 0; j < 150; j++) {
            f32 dx = b_star[i][0] - b_star[j][0], dy = b_star[i][1] - b_star[j][1], dz = b_star[i][2] - b_star[j][2];
            f32 d = in_len(in_len(dx, dy), dz);
            if (j != i && d < bd) { bd = d; best = j; }
        }
        if (best > i) { b_link[b_nlink][0] = (u16)i; b_link[b_nlink++][1] = (u16)best; }
    }
    b_made = 1;
}

static void cand_prepare(void) {
    if (!b_made) b_sky();
    ik_backdrop(IN_DEEP, IN_EDGE, 1, 0);
}

static void cand_frame(f32 t) {
    f32 px = in_max(1, ik_U / 520);
    f32 e = in_smooth(0.2f, 2.3f, t), ap = 1 - e;    /* apart .. in one plane */
    f32 D = 3.2f + 2.4f * (1 - in_out3(t / 2.2f)), yaw = -1.0f * ap, el = 0.85f * ap;
    f32 show = in_smooth(0, 0.5f, t), since = t - B_LOCK;
    IkCam c;
    ik_cam(&c, D * in_sin(yaw) * in_cos(el), D * in_sin(el), D * in_cos(yaw) * in_cos(el), 0, 0, 0, 0.3f * ap, 3.2f * ik_U, ik_cx, ik_cy);
    b_bgk = show;
    ik_fade = 1 - in_smooth(4.32f, 4.68f, t);

    /* the stars, the lines between them */
    f32 sx[B_STARS], sy[B_STARS];
    for (int i = 0; i < B_STARS; i++) {
        f32 dp, b = b_star[i][3], tint = b_star[i][4];
        sx[i] = -1e6f;
        if (!ik_proj(&c, b_star[i][0], b_star[i][1], b_star[i][2], &sx[i], &sy[i], &dp)) { sx[i] = -1e6f; continue; }
        InRgb col = in_mix(tint < 0.75f ? IN_CORE : IN_AMBER, IN_WHITE, 0.5f);
        if (i >= B_STARS - 30) {                     /* dust near the eye: large, soft, gone before the machine is */
            f32 a = 0.3f * show * (1 - in_smooth(1.6f, 2.4f, t));
            ik_dot(0, sx[i], sy[i], 0.5f, (5 + 9 * b) * px * 3.2f / dp, IN_CYAN, 0, a);
            continue;
        }
        f32 tw = 0.78f + 0.22f * in_sin(t * (2 + 5 * tint) + (f32)i);
        ik_dot(0, sx[i], sy[i], (0.5f + 1.0f * b) * px, b > 0.4f ? 8 * px * b : 0, col, 1.5f * b * tw * show, 0.35f * b * show);
    }
    for (int i = 0; i < b_nlink; i++) {
        int a = b_link[i][0], b = b_link[i][1];
        if (sx[a] > -1e5f && sx[b] > -1e5f) ik_seg(0, sx[a], sy[a], sx[b], sy[b], 0.5f * px, 0, IN_STEEL, 0.34f * show, 0);
    }

    /* the chart's graticule: a sphere of lines far round it all, tilted */
    for (int g = 0; g < 17; g++) {                   /* twelve meridians, five parallels */
        f32 lx = 0, ly = 0;
        int lok = 0, n = g < 12 ? 40 : 72;
        for (int j = 0; j <= n; j++) {
            f32 lat = g < 12 ? (-80 + 160.0f * j / n) * (IN_TAU / 360) : (g - 14) * 30 * (IN_TAU / 360);
            f32 lon = g < 12 ? g * 30 * (IN_TAU / 360) : j * (IN_TAU / n);
            f32 x = 8 * in_cos(lat) * in_cos(lon), y = 8 * in_sin(lat), z = 8 * in_cos(lat) * in_sin(lon);
            f32 y2 = y * 0.92f - z * 0.39f, z2 = y * 0.39f + z * 0.92f, px2, py2, dp;
            int ok = ik_proj(&c, x, y2, z2, &px2, &py2, &dp);
            if (ok && lok) ik_seg(0, lx, ly, px2, py2, 0.5f * px, 0, IN_CYAN, 0.2f * show, 0);
            lx = px2; ly = py2; lok = ok;
        }
    }

    /* the orbits and their bodies */
    static const u32 body[B_RINGS] = {0xFFE6A8, 0xFFB25C, 0x4CC9FF, 0xFFFFFF, 0x9DB6DD, 0xB7A6FF};
    f32 pre = t - ik_ramp(0.2f, 2.3f, t);            /* the time spent apart: the planes stop turning as they meet */
    for (int k = 0; k < B_RINGS; k++) {
        f32 inc = b_inc[k] * ap, node = b_node[k] + b_prec[k] * pre, R = b_rad[k];
        f32 cn = in_cos(node), sn = in_sin(node), ci = in_cos(inc), si = in_sin(inc);
        f32 gone = k < 2 ? in_smooth(2.3f, 2.75f, t) : 0.8f * in_smooth(2.3f, 3.0f, t);   /* the inner two become brass */
        f32 alpha = show * (1 - gone), lx = 0, ly = 0, ld = 0;
        InRgb col = k < 2 ? IN_BRASS_HI : in_mix(IN_CYAN, IN_STEEL, 0.45f);
        int lok = 0;
        for (int j = 0; j <= 96; j++) {
            f32 a = j * (IN_TAU / 96), ca = in_cos(a), sa = in_sin(a), x, y, dp;
            int ok = ik_proj(&c, R * (cn * ca - sn * ci * sa), R * (sn * ca + cn * ci * sa), R * si * sa, &x, &y, &dp);
            if (ok && lok) {
                f32 near = in_sat(0.5f + (D - 0.5f * (dp + ld)) / (2 * R)), s = 3.2f / dp;   /* 1 at the orbit's front, 0 at its back */
                ik_seg(0, lx, ly, x, y, (0.45f + 0.55f * near) * px * s, (2.5f + 3 * near) * px * s, col,
                       alpha * (0.3f + 0.7f * near), alpha * 0.2f * (0.3f + 0.7f * near));
            }
            lx = x; ly = y; ld = dp; lok = ok;
        }
        f32 ph = b_from[k] + b_spin[k] * t, dir = b_spin[k] < 0 ? -1 : 1, ba = show * (k < 2 ? 1 - gone : 1 - 0.55f * gone);
        InRgb bc = in_hex(body[k]);
        lok = 0;
        for (int j = 0; j <= 18; j++) {              /* the trail behind it, then itself */
            f32 a = ph - dir * j * 0.055f, ca = in_cos(a), sa = in_sin(a), x, y, dp;
            int ok = ik_proj(&c, R * (cn * ca - sn * ci * sa), R * (sn * ca + cn * ci * sa), R * si * sa, &x, &y, &dp);
            if (ok && lok) ik_seg(0, lx, ly, x, y, 1.1f * px * 3.2f / dp, 0, bc, 0.55f * ba * in_sq(1 - j / 19.0f), 0);
            if (ok && j == 0) {
                f32 pr = in_max(1.3f * px, (0.008f + 0.0015f * k) * ik_U * 3.2f / dp);
                ik_dot(0, x, y, pr, pr * 4.5f, bc, 1.4f * ba, 0.5f * ba);
            }
            lx = x; ly = y; lok = ok;
        }
    }

    /* the light they go round; then the machine, straight on */
    IkMark *m = &b_mark;
    ik_mark_rest(m);
    ik_mark_place(m, ik_cx, ik_cy, ik_U * 3.2f / D);
    m->light = show * (1 + 0.7f * audio_exp(-in_sq((t - 0.35f) / 0.2f)));
    m->fine = in_smooth(2.05f, 2.7f, t);
    m->dial = in_smooth(1.95f, 2.65f, t);
    m->ra = in_smooth(2.25f, 2.65f, t);
    m->rs = 1 + 0.3f * (1 - in_out3((t - 2.25f) / 0.6f));
    ik_mark_turn(m, 0.3f * t - audio_exp(-2.6f * in_max(t - 2.25f, 0)));
    for (int i = 0; i < 2; i++) m->gg[i] = t < 2.6f + 0.1f * i ? 0 : in_back((t - 2.6f - 0.1f * i) / 0.32f);
    for (int i = 0; i < 3; i++) {
        f32 x = (t - 2.25f - 0.07f * i) / 0.52f;
        m->ca[i] = in_smooth(0, 0.45f, x);
        m->ck[i] = 0.34f * (1 - in_out3(x));
    }
    m->flash = since < 0 ? 0 : audio_exp(-since / 0.16f);
    m->shk = since < 0 ? 0 : audio_exp(-since / 0.2f);
    m->shr = 0.2f + 1.1f * since;
    m->cwhite = 0.55f * m->flash;
    m->turn = 0.9f * t;
    m->ma = in_smooth(B_LOCK + 0.08f, B_LOCK + 0.43f, t);
    for (int i = 0; i < 5; i++) {
        f32 x = (since - 0.13f - 0.06f * i) / 0.36f;
        m->ta[i] = in_smooth(0, 1, x);
        m->ts[i] = 0.4f * (1 - in_out3(x));
    }
    m->shine = (since - 0.58f) / 0.5f;
    m->shade = 0.35f * in_smooth(B_LOCK, B_LOCK + 0.4f, t);
}

static void cand_row(f32 *row, int y) {
    ik_bg_row(row, y, b_bgk);
    ik_prims_row(row, y, 0);
    ik_mark_row(&b_mark, row, y);
}

/* A low hum under it; three glass notes as the orbits come together; the dial's ticks; a thump and a bell. */
static Sound *cand_sound(void) {
    static const f32 bell[4][3] = {{587.33f, 0.5f, 0.6f}, {880.0f, 0.34f, 0.5f}, {1174.66f, 0.22f, 0.36f}, {1760.0f, 0.1f, 0.24f}};
    static const f32 note[3][3] = {{659.26f, 0.5f, 0.3f}, {783.99f, 0.5f, 0.3f}, {987.77f, 0.5f, 0.3f}};
    Sound *s = sound_new(CAND_STEPS / 60.0f), *p = sound_new(B_LOCK + 0.3f);
    synth_tone(p, 0, 0, 55, 55, WAVE_SINE, 0.6f);
    synth_tone(p, 0, 0, 82.41f, 82.41f, WAVE_SINE, 0.3f);
    synth_tone(p, 0, 0, 110, 110.6f, WAVE_TRIANGLE, 0.12f);
    synth_adsr(p, B_LOCK - 0.3f, 0.5f, 0, 0.01f);
    synth_add(s, p, 0, 0.55f);
    sound_free(p);
    ik_air(s, 0, B_LOCK - 0.4f, 0.5f, 520, 0.7f, 1, 0.35f);
    for (int i = 0; i < 3; i++) ik_bell(s, 0.55f + 0.55f * i, &note[i], 1, 1.0f, 0.17f, 0.16f + 0.03f * i);
    p = sound_new(0.04f);                            /* a tick: one for each long mark of the dial */
    synth_tone(p, 0, 0, 0, 0, WAVE_NOISE, 1);
    synth_highpass(p, 2600, 0.9f);
    synth_decay(p, 0, 0.004f);
    for (int i = 0; i < 12; i++) synth_add(s, p, 1.97f + i * (0.7f / 12), 0.1f + 0.012f * i);
    sound_free(p);
    ik_thump(s, B_LOCK - 0.01f, 120, 40, 0.8f);
    ik_bell(s, B_LOCK, bell, 4, 1.8f, 0.19f, 0.55f);
    synth_normalize(s, 0.85f);
    synth_adsr(s, 0.002f, 0, 1, 0.45f);
    return s;
}
