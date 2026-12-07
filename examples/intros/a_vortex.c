/* Candidate A - Vortex.
 * A flight down a tunnel of light: clouds and bright veins on its walls streaming past, rings of light coming
 * up out of the depth, sparks drawn out into streaks by the speed, the tunnel bending as it goes; blue and
 * violet at first, running hot towards amber as the flight is fastest. Out of the light at its far end the
 * machine comes, grows, and stops in front with a flash; the tunnel calms behind it and the words arrive from
 * the depth, letter by letter.
 *
 * How: the tunnel is made at half the size (soft anyway) - for each low pixel its angle and the log of its
 * distance from the tunnel's middle, which is what a wall's texture is laid out by: a step in log r is the
 * same step in depth everywhere, so the flight is one number added. Two layers of noise that tiles, at
 * different twists and speeds, and rings from the depth alone. */
#define CAND_NAME "VORTEX"
#define CAND_STEPS 282                               /* 4.7 seconds */
#define A_LOCK 2.8f                                  /* the machine stops */

static f32 a_tex[2][65536];                          /* noise that tiles, 256 x 256: clouds; ridges (veins) */
static int a_made;
static IkMark a_mark;
static struct { f32 cx, cy, bx, by, fly, rot, k; InRgb base, far, near, vein, ring, core; } a_v;

static f32 a_lat(int x, int y, int p, u32 seed) { return ik_rnd((u32)(x & (p - 1)) + seed * 131u, (u32)(y & (p - 1)) + seed * 977u); }

static f32 a_octave(int i, int j, int p, u32 seed) { /* smooth noise of p cells across the 256 */
    f32 fx = i * (p / 256.0f), fy = j * (p / 256.0f);
    int x = (int)fx, y = (int)fy;
    f32 ax = fx - x, ay = fy - y;
    ax = ax * ax * (3 - 2 * ax);
    ay = ay * ay * (3 - 2 * ay);
    return (a_lat(x, y, p, seed) * (1 - ax) + a_lat(x + 1, y, p, seed) * ax) * (1 - ay) +
           (a_lat(x, y + 1, p, seed) * (1 - ax) + a_lat(x + 1, y + 1, p, seed) * ax) * ay;
}

static void a_textures(void) {
    for (int j = 0; j < 256; j++)
        for (int i = 0; i < 256; i++) {
            f32 sum = 0, ridge = 0, amp = 0.5f;
            for (int o = 0; o < 5; o++, amp *= 0.5f) {
                sum += amp * a_octave(i, j, 4 << o, (u32)o);
                ridge += amp * (1 - in_abs(2 * a_octave(i, j, 4 << o, (u32)o + 16) - 1));
            }
            a_tex[0][j * 256 + i] = in_sat((sum / 0.96875f - 0.5f) * 2.1f + 0.5f);
            a_tex[1][j * 256 + i] = ridge / 0.96875f;
        }
    a_made = 1;
}

static inline f32 a_sample(const f32 *t, f32 u, f32 v) {   /* u, v in texels, not below 0; it wraps */
    i32 iu = (i32)u, iv = (i32)v;
    f32 fu = u - (f32)iu, fv = v - (f32)iv;
    const f32 *r0 = t + ((iv & 255) << 8), *r1 = t + (((iv + 1) & 255) << 8);
    int a = iu & 255, b = (iu + 1) & 255;
    f32 x0 = r0[a] + (r0[b] - r0[a]) * fu, x1 = r1[a] + (r1[b] - r1[a]) * fu;
    return x0 + (x1 - x0) * fv;
}

static void cand_prepare(void) {
    if (!a_made) a_textures();
    ik_lo_need();
}

/* a row of the tunnel, at half size */
static void a_tunnel(void *ctx, int j) {
    (void)ctx;
    f32 *o = ik_lo + (usize)j * (ik_lw + 2) * 3;
    f32 Y0 = ((f32)(2 * (j - 1) + 1) - a_v.cy) * ik_iU, fly = a_v.fly, k = a_v.k, rot = a_v.rot;
    for (int i = 0; i < ik_lw + 2; i++, o += 3) {
        f32 X = ((f32)(2 * (i - 1) + 1) - a_v.cx) * ik_iU, Y = Y0;
        f32 r2 = X * X + Y * Y, s = 0.08f / (r2 + 0.08f);
        X -= a_v.bx * s;                             /* the far end lies off to one side: the tunnel bends */
        Y -= a_v.by * s;
        r2 = X * X + Y * Y + 1e-7f;
        f32 lr = 0.5f * ik_log2(r2), th = ik_atan2t(Y, X);
        f32 n1 = a_sample(a_tex[0], th * 256 - lr * 22 + rot + 8192, (lr - fly) * 16 + 8192);
        f32 n2 = a_sample(a_tex[1], th * 512 + lr * 40 - rot * 1.7f + n1 * 30 + 8192, (lr - fly * 1.5f) * 22 + 8192);
        n2 *= n2; n2 *= n2; n2 *= n2;                /* only the ridges' crests: veins */
        f32 q = (lr - fly) * 0.9f + n1 * 0.22f + 64;  /* rings, every 1.1 octaves of depth, bent by the clouds */
        q -= (f32)(i32)q;
        q = 4 * q * (1 - q);
        q *= q; q *= q;
        q *= q * q; q *= q;                          /* a thin one */
        f32 wall = r2 / (r2 + 0.012f), vig = 1 / (1 + 0.5f * r2), core = 1 / (1 + r2 * 180);
        f32 L = wall * vig * k, c2 = n1 * n1, v = n2 * (0.35f + 0.65f * n1), hot = core * (1 + 2 * core) * k, bs = vig * k;
        o[0] = a_v.base.r * bs + L * ((a_v.far.r + (a_v.near.r - a_v.far.r) * wall) * c2 + a_v.vein.r * v + a_v.ring.r * q) + a_v.core.r * hot;
        o[1] = a_v.base.g * bs + L * ((a_v.far.g + (a_v.near.g - a_v.far.g) * wall) * c2 + a_v.vein.g * v + a_v.ring.g * q) + a_v.core.g * hot;
        o[2] = a_v.base.b * bs + L * ((a_v.far.b + (a_v.near.b - a_v.far.b) * wall) * c2 + a_v.vein.b * v + a_v.ring.b * q) + a_v.core.b * hot;
    }
}

static InRgb a_scale(InRgb c, f32 k) { InRgb r = {c.r * k, c.g * k, c.b * k}; return r; }

static void cand_frame(f32 t) {
    f32 px = in_max(1, ik_U / 520);                  /* a line's pixel, larger on a large screen */
    f32 speed = 0.45f + 2.5f * in_smooth(0.2f, 1.5f, t) - 2.55f * in_smooth(A_LOCK - 0.45f, A_LOCK + 0.35f, t);
    f32 sway = 1 - in_smooth(A_LOCK - 0.9f, A_LOCK - 0.1f, t);
    f32 heat = in_smooth(0.9f, 2.1f, t) * (1 - in_smooth(A_LOCK - 0.1f, A_LOCK + 0.6f, t));
    f32 calm = in_smooth(A_LOCK - 0.1f, A_LOCK + 0.7f, t), since = t - A_LOCK;
    f32 flash = since < 0 ? 0 : audio_exp(-since / 0.16f);

    a_v.fly = 0.45f * t + 2.5f * ik_ramp(0.2f, 1.5f, t) - 2.55f * ik_ramp(A_LOCK - 0.45f, A_LOCK + 0.35f, t);
    a_v.rot = 30 * t;
    a_v.bx = 0.2f * sway * in_sin(1.3f * t + 0.5f);
    a_v.by = 0.13f * sway * in_sin(1.9f * t + 2.0f);
    a_v.cx = ik_w * 0.5f;
    a_v.cy = ik_h * 0.5f + (ik_cy - ik_h * 0.5f) * in_smooth(1.4f, A_LOCK, t);
    a_v.k = in_smooth(0, 0.5f, t) * (1 - 0.45f * calm);
    a_v.base = in_hex(0x04060F);
    a_v.far = a_scale(in_mix(IN_VIOLET, IN_AMBER, 0.55f * heat), 0.95f);
    a_v.near = a_scale(in_mix(in_hex(0x2456D8), IN_VIOLET, 0.35f * heat), 0.85f);
    a_v.vein = a_scale(in_mix(IN_CYAN, in_hex(0xFFC27A), heat), 1.25f + 0.5f * heat);
    a_v.ring = a_scale(in_mix(IN_CORE, in_hex(0xFFE2B0), heat), 0.42f + 0.3f * heat);
    a_v.core = a_scale(in_mix(IN_CORE, in_hex(0xFFEBD0), heat), 0.55f + 0.9f * in_smooth(1.2f, A_LOCK, t) * (1 - 0.6f * calm) + 2.2f * flash);
    ik_fade = 1 - in_smooth(4.32f, 4.68f, t);
    tough_parallel(a_tunnel, 0, ik_lh + 2);

    /* sparks flying out of the depth, drawn out by the speed */
    InRgb sc = in_mix(in_mix(IN_CYAN, IN_WHITE, 0.6f), in_hex(0xFFD9A0), heat);
    for (u32 i = 0; i < 130; i++) {
        f32 ang = ik_rnd(i, 1) * IN_TAU, sp = 0.7f + 0.9f * ik_rnd(i, 3), br = 0.25f + 0.75f * ik_rnd(i, 4);
        f32 z = ik_rnd(i, 2) + a_v.fly * sp * 0.13f;
        z -= in_floor(z);
        f32 l1 = -5.2f + 6.6f * z, r1 = ik_pow2(l1), r0 = ik_pow2(l1 - 0.03f - speed * sp * 0.05f);
        f32 ca = in_cos(ang), sa = in_sin(ang), s1 = 0.08f / (r1 * r1 + 0.08f), s0 = 0.08f / (r0 * r0 + 0.08f);
        f32 a = in_sat(z * 5) * in_sat((1 - z) * 6) * br * a_v.k * (0.3f + 0.7f * in_sat(speed / 2.5f));
        ik_seg(0, a_v.cx + (ca * r0 + a_v.bx * s0) * ik_U, a_v.cy + (sa * r0 + a_v.by * s0) * ik_U,
               a_v.cx + (ca * r1 + a_v.bx * s1) * ik_U, a_v.cy + (sa * r1 + a_v.by * s1) * ik_U,
               (0.5f + 1.2f * z) * px, (2 + 6 * z) * px, sc, 1.3f * a, 0.45f * a);
    }

    /* the machine, out of the far end: small and far, then here */
    IkMark *m = &a_mark;
    ik_mark_rest(m);
    m->on = t > 1.7f;
    f32 s = since < 0 ? 1.04f * audio_exp(3.4f * since) : 1 + 0.04f * audio_exp(-since / 0.15f);
    ik_mark_place(m, a_v.cx + a_v.bx * ik_U, a_v.cy + a_v.by * ik_U, s * ik_U);
    m->fill = in_smooth(1.7f, 2.0f, t);
    ik_mark_turn(m, 0.3f * t - 1.6f * audio_exp(-2.2f * in_max(t - 1.7f, 0)));
    m->turn = 0.9f * t;
    m->flash = flash;
    m->shk = since < 0 ? 0 : audio_exp(-since / 0.22f);
    m->shr = 0.2f + 1.3f * since;
    m->cwhite = 0.55f * flash;
    m->ma = in_smooth(A_LOCK + 0.1f, A_LOCK + 0.45f, t);
    for (int i = 0; i < 5; i++) {
        f32 x = (since - 0.12f - 0.07f * i) / 0.42f;
        m->ta[i] = in_smooth(0, 0.6f, x);
        m->tz[i] = 0.5f + 0.5f * in_out3(x);
    }
    m->shine = (since - 0.85f) / 0.5f;
    m->shade = 0.5f * in_smooth(A_LOCK - 0.1f, A_LOCK + 0.4f, t);
}

static void cand_row(f32 *row, int y) {
    ik_lo_row(row, y);
    ik_prims_row(row, y, 0);
    ik_mark_row(&a_mark, row, y);
}

/* A low tone rising with the flight and air rushing ever higher; at the stop a thump and a wide, open chord. */
static Sound *cand_sound(void) {
    static const f32 chord[5][3] = {{220.0f, 0.5f, 0.9f}, {329.63f, 0.36f, 0.8f}, {493.88f, 0.26f, 0.6f}, {659.26f, 0.16f, 0.5f}, {987.77f, 0.07f, 0.35f}};
    Sound *s = sound_new(CAND_STEPS / 60.0f), *p = sound_new(A_LOCK + 0.2f);
    synth_tone(p, 0, 0, 38, 104, WAVE_SINE, 0.7f);
    synth_tone(p, 0, 0, 57, 156, WAVE_SINE, 0.22f);
    synth_tone(p, 0, 0, 76, 208, WAVE_TRIANGLE, 0.1f);
    synth_adsr(p, A_LOCK - 0.15f, 0.33f, 0, 0.01f);
    synth_adsr(p, A_LOCK - 0.15f, 0.33f, 0, 0.01f);
    synth_add(s, p, 0, 0.6f);
    sound_free(p);
    ik_air(s, 0, A_LOCK - 0.25f, 0.4f, 420, 0.8f, 0, 0.5f);
    ik_air(s, 0, A_LOCK - 0.1f, 0.22f, 1100, 1.0f, 1, 0.4f);
    ik_air(s, 0, A_LOCK - 0.05f, 0.16f, -3000, 0.8f, 2, 0.25f);
    ik_thump(s, A_LOCK - 0.01f, 110, 36, 0.9f);
    ik_bell(s, A_LOCK, chord, 5, 1.9f, 0.23f, 0.5f);
    synth_normalize(s, 0.85f);
    synth_adsr(s, 0.002f, 0, 1, 0.45f);
    return s;
}
