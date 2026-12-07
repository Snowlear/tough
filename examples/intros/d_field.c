/* Candidate D - Field.
 * A lattice of points of light lying flat and running off into the distance, seen from above and behind: two
 * sources send rings of waves through it and the lattice rises and falls where they meet, bright on the
 * crests, dark where the two cancel. The sources circle in on each other; then the points leave the field -
 * nearest the sources first - swing up towards the eye and come down again as the machine and the words,
 * each point taking its place and its colour in them. For a moment the mark is made of points; a flash, and it
 * is solid, and turning. The points with no place fly past the eye and are gone.
 *
 * How: every point is a place on the ground plane, put through an eye each frame at the height the two waves
 * give it there; near ones are large and bright, far ones small and dim. Their places in the mark are taken
 * from the mark itself: it is drawn once, unseen, and sampled on a jittered grid. */
#define CAND_NAME "FIELD"
#define CAND_STEPS 282                               /* 4.7 seconds */
#define D_LIFT 1.9f                                  /* the first points leave the field */
#define D_LOCK 3.1f                                  /* the mark is solid */
#define D_MAX 13000
#define D_H 1.15f                                    /* the eye's height over the field */
#define D_SA 0.6947f                                 /* it looks down by 44 degrees: the sine, the cosine */
#define D_CA 0.7193f
#define D_MIDZ 2.4f                                  /* the sources circle this far ahead */

typedef struct { f32 x, z, tx, ty, t0, dur, arc; InRgb col; int has, stay; } DPoint;   /* has: a place in the mark; stay: never leaves */
static DPoint d_pt[D_MAX];
static f32 d_place[7500][5];                        /* the places in the mark: where, what colour */
static int d_idx[D_MAX], d_n;
static f32 d_dot, d_bgk;                             /* a landed point's radius, pixels */
static IkMark d_mark;

static void cand_prepare(void) {
    f32 f = 1.25f * ik_U, ah = ik_w * 0.5f / f, bv = ik_h * 0.5f / f;
    f32 den = D_SA - bv * D_CA;                      /* the top of the screen looks this far along the field */
    f32 zfar = den > 0.14f ? in_min(D_H / den * (D_CA + bv * D_SA), 7.5f) : 7.5f, znear = D_H / (D_SA + bv * D_CA) * (D_CA - bv * D_SA);
    f32 s = 0.07f;
    for (int pass = 0; pass < 2; pass++) {           /* a lattice of some 9000 points over what the eye sees: count, then lay it */
        d_n = 0;
        for (int j = (int)in_floor((znear - 0.15f) / s); j * s < zfar + 0.75f; j++) {
            f32 z = j * s, half = ah * (D_H * D_SA + in_max(z, 0.1f) * D_CA) + 0.25f;
            for (int i = -(int)(half / s) - 1; i <= (int)(half / s) + 1; i++) {
                if (pass && d_n < D_MAX) {           /* every other one of every other row stays: a lattice still, twice as wide */
                    d_pt[d_n].x = i * s; d_pt[d_n].z = z; d_pt[d_n].has = 0;
                    d_pt[d_n].stay = !(i & 1) && !(j & 1);
                }
                d_n++;
            }
        }
        if (!pass) s *= ik_sqrt((f32)d_n / 9000);
    }
    if (d_n > D_MAX) d_n = D_MAX;

    /* the mark, drawn where it will stand: how much of it is solid, then a place in it for most of the points */
    IkMark m;
    ik_mark_rest(&m);
    ik_mark_place(&m, ik_cx, ik_cy, ik_U);
    f32 *row = ik_rows;
    int solid = 0, nt = 0, want = (int)in_min(d_n * 0.64f, 7400);
    for (int pass = 0; pass < 2; pass++) {
        f32 step = pass ? in_max(ik_sqrt((f32)solid * 4 / (f32)want), 1.5f) : 2;
        if (pass) d_dot = in_max(0.48f * step, 0.7f);
        for (f32 fy = m.y0 + step * 0.5f; fy < m.y1; fy += step) {
            int y = (int)fy;
            for (int x = m.x0 * 3; x < m.x1 * 3; x++) row[x] = 0;
            ik_mark_row(&m, row, y);
            for (f32 fx = m.x0 + step * 0.5f; fx < m.x1; fx += step) {
                int x = (int)(fx + (pass ? (ik_rnd((u32)(i32)fx, (u32)y) - 0.5f) * step * 0.7f : 0));
                if (x < m.x0 || x >= m.x1 || row[x * 3] + row[x * 3 + 1] + row[x * 3 + 2] < 0.3f) continue;
                if (!pass) { solid++; continue; }
                if (nt >= 7500) break;
                d_place[nt][0] = x + 0.5f; d_place[nt][1] = y + 0.5f;
                d_place[nt][2] = row[x * 3]; d_place[nt][3] = row[x * 3 + 1]; d_place[nt++][4] = row[x * 3 + 2];
            }
        }
    }
    int free = 0;                                    /* the places dealt out at random among the points that leave */
    for (int i = 0; i < d_n; i++)
        if (!d_pt[i].stay) d_idx[free++] = i;
    for (int i = free - 1; i > 0; i--) {
        int j = (int)(ik_hash((u32)i, 77) % (u32)(i + 1)), k = d_idx[i];
        d_idx[i] = d_idx[j];
        d_idx[j] = k;
    }
    for (int k = 0; k < nt && k < free; k++) {
        DPoint *p = &d_pt[d_idx[k]];
        p->tx = d_place[k][0]; p->ty = d_place[k][1];
        p->col.r = d_place[k][2]; p->col.g = d_place[k][3]; p->col.b = d_place[k][4];
        p->has = 1;
    }
    for (int i = 0; i < d_n; i++) {                  /* when each leaves: the nearer the sources, the sooner */
        DPoint *p = &d_pt[i];
        f32 far = in_sat(in_len(p->x, p->z - D_MIDZ) / 3.5f);
        p->t0 = D_LIFT + 0.42f * far + 0.1f * ik_rnd((u32)i, 5);
        p->dur = 0.58f + 0.2f * ik_rnd((u32)i, 6);
        p->arc = (ik_rnd((u32)i, 7) - 0.5f) * 0.9f;
    }
    ik_backdrop(IN_DEEP, IN_EDGE, 1, 0);
}

static void cand_frame(f32 t) {
    f32 px = in_max(1, ik_U / 520), f = 1.25f * ik_U, mx = ik_w * 0.5f, my = ik_h * 0.5f;
    f32 ez = 0.2f * (t - 0.7f * ik_ramp(1.2f, 2.2f, t));            /* the eye moves on over the field, then all but stops */
    f32 env = in_smooth(0, 0.7f, t), sep = 1.9f - 1.35f * in_smooth(0.5f, 2.0f, t), ph = 0.8f * t + 0.4f;
    f32 s1x = -0.5f * sep * in_cos(ph), s1z = D_MIDZ - 0.5f * sep * in_sin(ph), s2x = -s1x, s2z = 2 * D_MIDZ - s1z;
    f32 kw = IN_TAU / 0.42f, om = kw * 0.85f;        /* waves 0.42 long, 0.85 a second */
    f32 land = 1 - in_smooth(2.95f, 3.35f, t), since = t - D_LOCK;
    f32 rest = in_smooth(D_LIFT, D_LOCK + 0.3f, t);   /* the field going quiet under what is left of it */
    InRgb low = in_hex(0x1D3F9E), crest = in_hex(0xFFE9C4);
    d_bgk = 0.45f + 0.55f * in_smooth(2.7f, 3.3f, t);
    ik_fade = in_smooth(0, 0.4f, t) * (1 - in_smooth(4.32f, 4.68f, t));

    /* the two sources and the rings going out from them, on the field */
    f32 emit = env * (1 - in_smooth(D_LIFT, D_LIFT + 0.5f, t));
    for (int k = 0; k < 2 && emit > 0.01f; k++) {
        f32 cx = k ? s2x : s1x, cz = (k ? s2z : s1z) - ez, depth = D_H * D_SA + cz * D_CA, up = -D_H * D_CA + cz * D_SA;
        if (depth < 0.2f) continue;
        ik_dot(0, mx + f * cx / depth, my - f * up / depth, 2.2f * px, 0.11f * f / depth, IN_CORE, 1.4f * emit, 0.55f * emit);
        for (int n = 0; n < 5; n++) {
            f32 frac = 0.85f * t / 0.42f, R = 0.42f * ((f32)n + frac - in_floor(frac)), a = 0.3f * emit * (1 - R / 2.1f), lx = 0, ly = 0;
            for (int j = 0; j <= 40; j++) {
                f32 an = j * (IN_TAU / 40), z = cz + R * in_sin(an), d2 = D_H * D_SA + z * D_CA;
                f32 x = mx + f * (cx + R * in_cos(an)) / d2, y = my - f * (-D_H * D_CA + z * D_SA) / d2;
                if (j && d2 > 0.2f) ik_seg(0, lx, ly, x, y, 0.6f * px, 3 * px, IN_CYAN, a, 0.3f * a);
                lx = x; ly = y;
            }
        }
    }

    for (int i = 0; i < d_n; i++) {
        const DPoint *p = &d_pt[i];
        f32 u = p->stay ? 0 : (t - p->t0) / p->dur;
        if (u >= 1) {                                /* landed: a point of the mark, until that is solid */
            if (p->has && land > 0) ik_dot(1, p->tx, p->ty, d_dot, d_dot * 2.5f, p->col, 0.95f * land, 0.12f * land);
            continue;
        }
        /* where the waves have it now */
        f32 d1 = ik_sqrt(in_sq(p->x - s1x) + in_sq(p->z - s1z)), d2 = ik_sqrt(in_sq(p->x - s2x) + in_sq(p->z - s2z));
        f32 hgt = env * (1 - 0.7f * rest) * (in_sin(kw * d1 - om * t) / (1 + 0.7f * d1) + in_sin(kw * d2 - om * t) / (1 + 0.7f * d2));
        f32 vy = 0.115f * hgt - D_H, vz = p->z - ez, depth = in_max(-vy * D_SA + vz * D_CA, 0.15f);
        f32 fx = mx + f * p->x / depth, fy = my - f * (vy * D_CA + vz * D_SA) / depth;
        f32 hn = in_sat(0.5f + 0.42f * hgt), fr = in_max(0.0056f * f / depth * (0.5f + 1.1f * hn), 0.45f);
        f32 fi = (0.07f + 0.93f * hn * hn * (0.4f + 0.6f * hn)) * 1.25f / (1 + 0.11f * depth * depth);
        InRgb fc = in_mix(in_mix(low, IN_CYAN, in_sat(hn * 1.5f)), crest, in_sat((hn - 0.68f) * 2.6f));
        if (u <= 0) {
            if (p->stay) {                           /* what stays lies dim under the mark, and clear of its middle */
                f32 away = in_sat((in_len(fx - ik_cx, fy - ik_cy) * ik_iU - 0.4f) / 0.3f);
                fi = (fi + (0.1f - fi) * rest) * (1 - rest * (1 - away)) + 0.22f * rest * away / (1 + 0.11f * depth * depth);
            }
            ik_dot(0, fx, fy, fr, depth < 2.6f ? fr * 3 : 0, fc, fi, 0.25f * fi);
            continue;
        }
        f32 e = u * u * (3 - 2 * u), b = in_sin(3.14159265f * u);
        if (p->has) {                                /* up towards the eye, and down into its place */
            f32 dx = p->tx - fx, dy = p->ty - fy, r = (fr + (d_dot - fr) * e) * (1 + 1.3f * b), I = (fi + (0.95f - fi) * e) * (1 + 0.5f * b);
            ik_dot(1, fx + dx * e - dy * p->arc * b, fy + dy * e + dx * p->arc * b, r, r * 3, in_mix(fc, p->col, e), I, 0.28f * I);
        } else {                                     /* no place: past the eye and gone */
            f32 e2 = u * u, r = fr * (1 + 7 * e2), I = fi * (1 - u) / (1 + 4 * e2);
            ik_dot(1, fx + (fx - mx) * 1.4f * e2, fy + (fy - my) * 1.4f * e2 - 0.1f * ik_U * e2, r, r * 2.5f, fc, I, 0.35f * I);
        }
    }

    IkMark *m = &d_mark;
    ik_mark_rest(m);
    ik_mark_place(m, ik_cx, ik_cy, ik_U);
    m->on = t > 2.8f;
    m->fill = in_smooth(2.9f, 3.3f, t);
    m->light = 0.7f * m->fill;
    ik_mark_turn(m, 0.4f * ik_ramp(D_LOCK, D_LOCK + 0.7f, t));
    m->turn = 0.9f * ik_ramp(D_LOCK, D_LOCK + 0.5f, t);
    m->flash = since < 0 ? 0 : audio_exp(-since / 0.16f);
    m->shk = since < 0 ? 0 : audio_exp(-since / 0.22f);
    m->shr = 0.2f + 1.2f * since;
    m->cwhite = 0.5f * m->flash;
    m->shine = (since - 0.35f) / 0.5f;
    m->shade = 0.3f * m->fill;
}

static void cand_row(f32 *row, int y) {
    ik_bg_row(row, y, d_bgk);
    ik_prims_row(row, y, 0);
    ik_mark_row(&d_mark, row, y);
    ik_prims_row(row, y, 1);
}

/* Two tones a little apart, beating against each other, the beat slowing as they close to one; a rising
 * shimmer as the points fly; a thump and a clear chord when the mark is whole. */
static Sound *cand_sound(void) {
    static const f32 chord[5][3] = {{329.63f, 0.5f, 0.8f}, {493.88f, 0.36f, 0.65f}, {659.26f, 0.26f, 0.5f}, {830.61f, 0.14f, 0.4f}, {987.77f, 0.1f, 0.3f}};
    Sound *s = sound_new(CAND_STEPS / 60.0f), *p = sound_new(D_LOCK + 0.25f);
    synth_tone(p, 0, 0, 110, 110, WAVE_SINE, 0.5f);
    synth_tone(p, 0, 0, 115, 110, WAVE_SINE, 0.5f);
    synth_tone(p, 0, 0, 220, 220, WAVE_SINE, 0.16f);
    synth_tone(p, 0, 0, 227, 220, WAVE_SINE, 0.16f);
    synth_adsr(p, D_LOCK - 0.1f, 0.33f, 0, 0.01f);
    synth_add(s, p, 0, 0.6f);
    sound_free(p);
    ik_air(s, D_LIFT - 0.3f, D_LOCK - D_LIFT + 0.25f, 0.2f, -3600, 0.8f, 1, 0.3f);
    ik_air(s, D_LIFT - 0.3f, D_LOCK - D_LIFT + 0.2f, 0.3f, 1400, 1.0f, 0, 0.25f);
    ik_thump(s, D_LOCK - 0.01f, 115, 38, 0.85f);
    ik_bell(s, D_LOCK, chord, 5, 1.6f, 0.2f, 0.55f);
    synth_normalize(s, 0.85f);
    synth_adsr(s, 0.002f, 0, 1, 0.45f);
    return s;
}
