/*
 * Tough sound: a mixer of many voices, sounds placed in the world, and sounds made in code.
 *
 * A Sound is mono samples at AUDIO_RATE, made with the synth_* helpers (oscillators, noise,
 * envelopes, filters, echo) - no files, no libraries. A voice plays a sound once or in a loop, with a
 * volume, a pan and a pitch that can change while it plays, and stops at once or fading out. A voice
 * placed in the world (snd_play3d, snd_move) is heard from the listener set each frame: quieter with
 * distance, duller far off (the air takes the highs first), panned by where it is round the listener's
 * head, and its pitch shifted as it comes or goes (Doppler, from how fast its distance changes).
 *
 * The mix is made on the platform's sound thread (plat_audio_open), block by block; the game's calls
 * and the mixer share the voices under a small lock. Without a sound device nothing is played and
 * nothing waits. --wav=file.wav renders the mix instead, step by step with the simulation (so a --shot
 * run gives the same file each time), and writes it when the run ends: a test.
 */
#include "tough.h"

#define VOICES 64
#define BLOCK 512                                    /* frames per mix block: 10.7 ms */

typedef struct {
    const Sound *snd, *next;                         /* next: what it goes on with at the end of snd (snd_queue) */
    u32 gen;                                         /* bumped when the slot is reused: stale handles do nothing */
    int on, loop, placed;
    double pos;                                      /* in samples */
    f32 vol, pan, pitch;                             /* as asked */
    f32 x, y, z, ref;                                /* in the world; full volume within ref metres */
    f32 gl, gr, doppler, lp, lp_state;               /* what the mix uses, eased block to block */
    f32 vx, vy, vz, moved;                           /* its velocity (m/s), from its moves; when it last moved (s, game time) */
    f32 fade, fade_step;                             /* fading out: 1 -> 0 */
} VoiceSlot;

static VoiceSlot voices[VOICES];
static volatile i32 mix_lock;
static f32 lis_x, lis_y, lis_z, lis_fx, lis_fz = 1, lis_vx, lis_vy, lis_vz, lis_t = -1;

/* the game's time in seconds, smooth between steps: velocities come from moves at this clock, not the mix's */
static f32 game_time(void) { return ((f32)tough_ticks + (f32)tough_alpha / FX) / 60.0f; }
static int audio_on, capture;
f32 audio_volume = 1;
int audio_ready;

static inline void lock(void) { while (__atomic_exchange_n(&mix_lock, 1, __ATOMIC_ACQUIRE)) {} }
static inline void unlock(void) { __atomic_store_n(&mix_lock, 0, __ATOMIC_RELEASE); }

/* ---------------------------------------------------------------- a little maths, no library */

static inline f32 absf_(f32 v) { return v < 0 ? -v : v; }
static inline f32 clampf_(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

f32 audio_sin(f32 x) {                               /* radians, any size */
    const f32 tau = 6.28318531f;
    x -= tau * (f32)(i64)(x / tau);
    if (x < 0) x += tau;
    if (x > 3.14159265f) x -= tau;                   /* -pi..pi */
    f32 y = 1.27323954f * x - 0.405284735f * x * absf_(x);   /* parabola, then one refinement */
    return 0.225f * (y * absf_(y) - y) + y;
}

/* e^x: x = n ln 2 + r with |r| <= ln 2 / 2, e^r by its series (good to a few parts in 10^8, so a
 * per-sample decay factor just under 1 is right), 2^n put into the exponent */
f32 audio_exp(f32 x) {
    if (x < -80) return 0;
    if (x > 80) x = 80;
    f32 nf = x * 1.44269504f;
    i32 n = (i32)(nf + (nf >= 0 ? 0.5f : -0.5f));
    f32 r = x - (f32)n * 0.693147181f;
    f32 e = 1 + r * (1 + r * (0.5f + r * (0.166666667f + r * (0.0416666667f + r * (0.00833333333f + r * 0.00138888889f)))));
    if (n < -125) return 0;
    union { f32 v; u32 u; } b = {e};
    b.u += (u32)n << 23;
    return b.v;
}
static f32 exp2_(f32 x) { return audio_exp(x * 0.693147181f); }   /* 2^x */

static f32 log2_(f32 x) {                            /* x > 0 */
    union { f32 v; u32 u; } b = {x};
    f32 e = (f32)((i32)(b.u >> 23 & 255) - 127);
    b.u = (b.u & 0x7FFFFF) | 0x3F800000;             /* the mantissa, 1..2 */
    f32 t = (b.v - 1) / (b.v + 1), t2 = t * t;
    return e + 2.88539008f * t * (1 + t2 * (0.33333333f + t2 * (0.2f + t2 * 0.14285714f)));
}

static f32 soft(f32 x) {                             /* soft clip, like tanh */
    if (x > 3) return 1;
    if (x < -3) return -1;
    f32 x2 = x * x;
    return x * (27 + x2) / (27 + 9 * x2);
}

static u32 noise_state = 0x9E3779B9u;
static inline f32 noise1(void) {                     /* -1..1 */
    noise_state ^= noise_state << 13;
    noise_state ^= noise_state >> 17;
    noise_state ^= noise_state << 5;
    return (f32)(i32)noise_state * (1.0f / 2147483648.0f);
}

/* ---------------------------------------------------------------- sounds made in code */

Sound *sound_new(f32 seconds) {
    Sound *s = plat_alloc(sizeof *s);
    s->n = (int)(seconds * AUDIO_RATE);
    if (s->n < 1) s->n = 1;
    s->s = plat_alloc(sizeof(f32) * (usize)s->n);
    return s;
}

void sound_free(Sound *s) {
    if (!s) return;
    lock();                                          /* no voice may go on reading it */
    for (int i = 0; i < VOICES; i++)
        if (voices[i].on && voices[i].snd == s) voices[i].on = 0;
    for (int i = 0; i < VOICES; i++)
        if (voices[i].next == s) voices[i].next = 0;
    unlock();
    plat_free(s->s, sizeof(f32) * (usize)s->n);
    plat_free(s, sizeof *s);
}

static void span(const Sound *s, f32 t0, f32 t1, int *a, int *b) {
    *a = (int)clampf_(t0 * AUDIO_RATE, 0, (f32)s->n);
    *b = t1 <= 0 ? s->n : (int)clampf_(t1 * AUDIO_RATE, 0, (f32)s->n);
}

/* add a wave from t0 to t1 seconds (t1 <= 0: to the end), its frequency gliding from f0 to f1 */
void synth_tone(Sound *s, f32 t0, f32 t1, f32 f0, f32 f1, int wave, f32 amp) {
    int a, b;
    span(s, t0, t1, &a, &b);
    f32 ph = 0, n = (f32)(b - a > 1 ? b - a - 1 : 1);
    f32 r = f0 > 0 && f1 > 0 ? f1 / f0 : 1;
    f32 lr = r != 1 ? log2_(r) : 0;                  /* for an even glide */
    for (int i = a; i < b; i++) {
        f32 f = f0 * exp2_(lr * (f32)(i - a) / n);
        ph += f / AUDIO_RATE;
        ph -= (f32)(i32)ph;
        f32 v;
        switch (wave) {
        case WAVE_SINE: v = audio_sin(ph * 6.28318531f); break;
        case WAVE_SQUARE: v = ph < 0.5f ? 1 : -1; break;
        case WAVE_SAW: v = 2 * ph - 1; break;
        case WAVE_TRIANGLE: v = ph < 0.5f ? 4 * ph - 1 : 3 - 4 * ph; break;
        default: v = noise1(); break;
        }
        s->s[i] += v * amp;
    }
}

/* attack, decay to the sustain level, release at the end (seconds); multiplies what is there */
void synth_adsr(Sound *s, f32 attack, f32 decay, f32 sustain, f32 release) {
    int na = (int)(attack * AUDIO_RATE), nd = (int)(decay * AUDIO_RATE), nr = (int)(release * AUDIO_RATE);
    for (int i = 0; i < s->n; i++) {
        f32 e = i < na ? (f32)i / na : i < na + nd ? 1 - (1 - sustain) * (f32)(i - na) / nd : sustain;
        if (i >= s->n - nr) e *= (f32)(s->n - i) / (nr ? nr : 1);
        s->s[i] *= e;
    }
}

/* a decay from 1: e^(-t / tau) from t0 on */
void synth_decay(Sound *s, f32 t0, f32 tau) {
    int a = (int)(t0 * AUDIO_RATE);
    f32 k = audio_exp(-1.0f / (tau * AUDIO_RATE)), e = 1;
    for (int i = a < 0 ? 0 : a; i < s->n; i++) { s->s[i] *= e; e *= k; }
}

/* the RBJ biquads: low pass, high pass, band pass (q: how narrow) */
static void biquad(Sound *s, int kind, f32 freq, f32 q) {
    f32 w = 6.28318531f * clampf_(freq, 10, AUDIO_RATE * 0.45f) / AUDIO_RATE;
    f32 sn = audio_sin(w), cs = audio_sin(w + 1.57079633f), al = sn / (2 * (q > 0.05f ? q : 0.05f));
    f32 b0, b1, b2, a0 = 1 + al, a1 = -2 * cs, a2 = 1 - al;
    if (kind == 0) { b0 = (1 - cs) / 2; b1 = 1 - cs; b2 = b0; }
    else if (kind == 1) { b0 = (1 + cs) / 2; b1 = -(1 + cs); b2 = b0; }
    else { b0 = al; b1 = 0; b2 = -al; }
    b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    f32 x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (int i = 0; i < s->n; i++) {
        f32 x = s->s[i], y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        s->s[i] = y;
    }
}
void synth_lowpass(Sound *s, f32 freq, f32 q) { biquad(s, 0, freq, q); }
void synth_highpass(Sound *s, f32 freq, f32 q) { biquad(s, 1, freq, q); }
void synth_bandpass(Sound *s, f32 freq, f32 q) { biquad(s, 2, freq, q); }

void synth_gain(Sound *s, f32 g) { for (int i = 0; i < s->n; i++) s->s[i] *= g; }
void synth_drive(Sound *s, f32 drive) { for (int i = 0; i < s->n; i++) s->s[i] = soft(s->s[i] * drive); }

void synth_normalize(Sound *s, f32 peak) {
    f32 m = 0;
    for (int i = 0; i < s->n; i++) m = absf_(s->s[i]) > m ? absf_(s->s[i]) : m;
    if (m > 1e-6f) synth_gain(s, peak / m);
}

/* echoes `delay` seconds apart, each `feedback` as loud as the one before */
void synth_echo(Sound *s, f32 delay, f32 feedback) {
    int d = (int)(delay * AUDIO_RATE);
    if (d < 1) return;
    for (int i = d; i < s->n; i++) s->s[i] += s->s[i - d] * feedback;
}

/* for a loop: the last `seconds` faded into the start, so it goes round without a click */
void synth_loopable(Sound *s, f32 seconds) {
    int k = (int)(seconds * AUDIO_RATE);
    if (k * 2 > s->n) k = s->n / 2;
    for (int i = 0; i < k; i++) {
        f32 t = (f32)i / k;
        s->s[i] = s->s[i] * t + s->s[s->n - k + i] * (1 - t);
    }
    s->n -= k;
}

/* another sound added in, from `at` seconds, at a volume */
void synth_add(Sound *s, const Sound *src, f32 at, f32 vol) {
    int a = (int)(at * AUDIO_RATE);
    for (int i = 0; i < src->n && a + i < s->n; i++)
        if (a + i >= 0) s->s[a + i] += src->s[i] * vol;
}

/* ---------------------------------------------------------------- voices */

static int handle_of(int i) { return (int)(voices[i].gen << 8 | (u32)i) + 1; }
static VoiceSlot *slot_of(int h) {
    if (h <= 0) return 0;
    int i = (h - 1) & 255;
    if (i >= VOICES) return 0;
    VoiceSlot *v = &voices[i];
    return v->on && v->gen == (u32)(h - 1) >> 8 ? v : 0;
}

static int start(const Sound *s, f32 vol, f32 pan, f32 pitch, int loop, int placed, f32 x, f32 y, f32 z, f32 ref) {
    if (!s || !s->n || (!audio_on && !capture)) return 0;
    lock();
    int best = -1;
    for (int i = 0; i < VOICES && best < 0; i++) if (!voices[i].on) best = i;
    if (best < 0) {                                  /* all busy: the quietest one-shot gives way */
        f32 q = 1e9f;
        for (int i = 0; i < VOICES; i++)
            if (!voices[i].loop && voices[i].gl + voices[i].gr < q) { q = voices[i].gl + voices[i].gr; best = i; }
    }
    int h = 0;
    if (best >= 0) {
        VoiceSlot *v = &voices[best];
        u32 gen = v->gen + 1;
        mem_set(v, 0, sizeof *v);
        v->gen = gen & 0x7FFFFF;
        v->snd = s; v->on = 1; v->loop = loop; v->placed = placed;
        v->vol = vol; v->pan = pan; v->pitch = pitch > 0.01f ? pitch : 0.01f;
        v->x = x; v->y = y; v->z = z; v->ref = ref > 0.1f ? ref : 0.1f;
        v->doppler = 1; v->lp = 1; v->fade = 1; v->moved = game_time();
        v->gl = v->gr = -1;                          /* the first block takes its gains at once */
        h = handle_of(best);
    }
    unlock();
    return h;
}

int snd_play(const Sound *s, f32 vol, f32 pan, f32 pitch, int loop) { return start(s, vol, pan, pitch, loop, 0, 0, 0, 0, 1); }
int snd_play3d(const Sound *s, f32 x, f32 y, f32 z, f32 ref, f32 vol, f32 pitch, int loop) { return start(s, vol, 0, pitch, loop, 1, x, y, z, ref); }

void snd_set(int h, f32 vol, f32 pitch) {
    lock();
    VoiceSlot *v = slot_of(h);
    if (v) { v->vol = vol; v->pitch = pitch > 0.01f ? pitch : 0.01f; }
    unlock();
}
void snd_pan(int h, f32 pan) { lock(); VoiceSlot *v = slot_of(h); if (v) v->pan = clampf_(pan, -1, 1); unlock(); }
void snd_move(int h, f32 x, f32 y, f32 z) {
    f32 t = game_time();
    lock();
    VoiceSlot *v = slot_of(h);
    if (v) {
        f32 dt = t - v->moved;
        if (dt > 1e-4f) {                            /* its velocity, eased: for the Doppler shift */
            f32 k = dt > 0.2f ? 1 : 0.5f;
            v->vx += ((x - v->x) / dt - v->vx) * k;
            v->vy += ((y - v->y) / dt - v->vy) * k;
            v->vz += ((z - v->z) / dt - v->vz) * k;
            v->moved = t;
        }
        v->x = x; v->y = y; v->z = z;
    }
    unlock();
}

void snd_stop(int h, f32 fade_seconds) {
    lock();
    VoiceSlot *v = slot_of(h);
    if (v) {
        if (fade_seconds <= 0) v->on = 0;
        else if (!v->fade_step) v->fade_step = 1.0f / (fade_seconds * AUDIO_RATE);
    }
    unlock();
}

void snd_queue(int h, const Sound *next) { lock(); VoiceSlot *v = slot_of(h); if (v) v->next = next; unlock(); }
int snd_queued(int h) { lock(); VoiceSlot *v = slot_of(h); int r = v && v->next; unlock(); return r; }

int snd_playing(int h) { lock(); int r = slot_of(h) != 0; unlock(); return r; }

void snd_stop_all(void) { lock(); for (int i = 0; i < VOICES; i++) voices[i].on = 0; unlock(); }

void audio_listener(f32 x, f32 y, f32 z, f32 fx, f32 fz) {
    f32 l = fx * fx + fz * fz, t = game_time(), dt = t - lis_t;
    lock();
    if (lis_t >= 0 && dt > 1e-4f && dt < 0.5f) {    /* the listener's velocity too */
        lis_vx += ((x - lis_x) / dt - lis_vx) * 0.5f;
        lis_vy += ((y - lis_y) / dt - lis_vy) * 0.5f;
        lis_vz += ((z - lis_z) / dt - lis_vz) * 0.5f;
    }
    if (dt > 1e-4f || lis_t < 0) lis_t = t;
    lis_x = x; lis_y = y; lis_z = z;
    if (l > 1e-8f) { f32 k = 1.0f / tough_sqrtf(l); lis_fx = fx * k; lis_fz = fz * k; }
    unlock();
}

/* ---------------------------------------------------------------- the mix */

/* where a voice is heard this block: its gains, its dullness, its Doppler */
static void place(VoiceSlot *v, f32 *gl, f32 *gr) {
    f32 vol = v->vol * audio_volume, pan = v->pan;
    if (v->placed) {
        f32 dx = v->x - lis_x, dy = v->y - lis_y, dz = v->z - lis_z;
        f32 d = tough_sqrtf(dx * dx + dy * dy + dz * dz), h = tough_sqrtf(dx * dx + dz * dz);
        vol *= v->ref / (d > v->ref ? d : v->ref);
        if (d > v->ref * 80) vol *= clampf_(2 - d / (v->ref * 80), 0, 1);   /* out of hearing */
        f32 rx = lis_fz, rz = -lis_fx;               /* the listener's right */
        pan = h > 0.01f ? (dx * rx + dz * rz) / h * clampf_(h / (v->ref * 0.5f), 0, 1) : 0;   /* close by: from all round */
        f32 behind = h > 0.01f ? clampf_(-(dx * lis_fx + dz * lis_fz) / h, 0, 1) : 0;
        f32 fc = 18000.0f / (1 + d / 120) * (1 - 0.35f * behind);   /* the air takes the highs; the head shades what is behind */
        v->lp = clampf_(6.28318531f * fc / AUDIO_RATE, 0.02f, 1);
        if (d > 0.01f) {                             /* coming or going: the pitch shifts (Doppler) */
            f32 vr = ((v->vx - lis_vx) * dx + (v->vy - lis_vy) * dy + (v->vz - lis_vz) * dz) / d;   /* + : drawing apart */
            f32 want = clampf_(343.0f / (343.0f + clampf_(vr, -200, 200)), 0.6f, 1.6f);
            v->doppler += (want - v->doppler) * 0.5f;
        }
    }
    f32 a = (clampf_(pan, -1, 1) + 1) * 0.785398163f;   /* equal power */
    *gl = vol * audio_sin(a + 1.57079633f);
    *gr = vol * audio_sin(a);
}

static f32 mixbuf[BLOCK * 2];

static void mix_block(i16 *out, int frames) {
    for (int i = 0; i < frames * 2; i++) mixbuf[i] = 0;
    lock();
    for (int k = 0; k < VOICES; k++) {
        VoiceSlot *v = &voices[k];
        if (!v->on) continue;
        f32 gl, gr;
        place(v, &gl, &gr);
        if (v->gl < 0) { v->gl = gl; v->gr = gr; }
        f32 dgl = (gl - v->gl) / frames, dgr = (gr - v->gr) / frames, step = v->pitch * v->doppler;
        const f32 *s = v->snd->s;
        int n = v->snd->n;
        for (int i = 0; i < frames; i++) {
            int p = (int)v->pos;
            if (p >= n) {
                if (v->next) {                       /* on with the sound that waits, from the very sample this one ended at */
                    v->snd = v->next;
                    v->next = 0;
                    s = v->snd->s;
                    v->pos -= n;
                    n = v->snd->n;
                } else if (!v->loop) { v->on = 0; break; }
                else v->pos -= n;
                p = (int)v->pos;
                if (p >= n) { v->on = 0; break; }
            }
            f32 t = (f32)(v->pos - p), a = s[p], b = s[p + 1 < n ? p + 1 : (v->loop ? 0 : p)];
            f32 x = a + (b - a) * t;
            v->lp_state += (x - v->lp_state) * v->lp;
            x = v->placed ? v->lp_state : x;
            if (v->fade_step) {
                x *= v->fade;
                v->fade -= v->fade_step;
                if (v->fade <= 0) { v->on = 0; break; }
            }
            v->gl += dgl; v->gr += dgr;
            mixbuf[2 * i] += x * v->gl;
            mixbuf[2 * i + 1] += x * v->gr;
            v->pos += step;
        }
    }
    unlock();
    for (int i = 0; i < frames * 2; i++) out[i] = (i16)(soft(mixbuf[i]) * 32000);   /* loud moments rounded off, never cracked */
}

static void fill(i16 *out, int frames) {
    while (frames > 0) {
        int f = frames > BLOCK ? BLOCK : frames;
        mix_block(out, f);
        out += 2 * f;
        frames -= f;
    }
}

/* ---------------------------------------------------------------- start, test capture, end */

static i16 *cap;
static usize cap_frames, cap_cap;
static const char *cap_path;

void audio_init(void) {
    cap_path = plat_arg("--wav=");
    if (cap_path) { capture = 1; return; }          /* a test: the mix into a file, no device */
    if (plat_has_arg("--nosound")) return;
    audio_on = audio_ready = plat_audio_open(AUDIO_RATE, BLOCK, fill);
}

/* each update step, in a capture: a sixtieth of a second of the mix */
void audio_step(void) {
    if (!capture) return;
    int frames = AUDIO_RATE / 60;
    if (cap_frames + (usize)frames > cap_cap) {
        usize nc = cap_cap ? cap_cap * 2 : (usize)AUDIO_RATE * 8;
        i16 *n = plat_alloc(sizeof(i16) * 2 * nc);
        if (cap) { mem_copy(n, cap, sizeof(i16) * 2 * cap_frames); plat_free(cap, sizeof(i16) * 2 * cap_cap); }
        cap = n;
        cap_cap = nc;
    }
    fill(cap + 2 * cap_frames, frames);
    cap_frames += (usize)frames;
}

void audio_close(void) {
    if (!capture || !cap_frames) return;
    char path[512];
    int k = 0;
    while (cap_path[k] && cap_path[k] != ' ' && k < 511) { path[k] = cap_path[k]; k++; }
    path[k] = 0;
    usize data = cap_frames * 4, size = 44 + data;
    u8 *b = plat_alloc(size);
    u32 h[11] = {0x46464952 /* RIFF */, (u32)(size - 8), 0x45564157 /* WAVE */, 0x20746D66 /* fmt  */, 16,
                 1 | 2 << 16, AUDIO_RATE, AUDIO_RATE * 4, 4 | 16 << 16, 0x61746164 /* data */, (u32)data};
    mem_copy(b, h, sizeof h);
    mem_copy(b + 44, cap, data);
    plat_write_file(path, b, size);
    plat_free(b, size);
}
