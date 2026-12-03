/* Tough example: a fast-scrolling 2D stress test - parallax layers and thousands of alpha-blended sprites.
 *   up / down - more / fewer sprites    left / right - scroll speed    F - toggle 60 FPS limit
 *   +/- - resolution    F11 - full screen    --sprites=N on the command line */
#include "tough.h"

#define MAX_SPRITES 50000
#define KINDS 6

typedef struct { i64 x, y, vx, vy, px, py; u8 kind; } Sprite;   /* FP units; px, py: previous update */

static Sprite sprites[MAX_SPRITES];
static int count = 2000;
static Image *orbs[KINDS], *stars, *mountains, *hills;
static i64 scroll, pscroll, speed = 3 * FP;
static const u32 colors[KINDS] = {0xD7263D, 0xF4E04D, 0x2EC4B6, 0x3A86FF, 0x8338EC, 0xFF006E};

/* a lit, anti-aliased ball with a soft alpha edge, drawn straight into an image */
static Image *make_orb(int r, u32 color) {
    Image *img = image_new(r * 2 + 2, r * 2 + 2);
    i64 cr = color >> 16 & 255, cg = color >> 8 & 255, cb = color & 255, c = r + 1;
    for (int y = 0; y < img->h; y++)
        for (int x = 0; x < img->w; x++) {
            i64 dx = (x - c) * 16 + 8, dy = (y - c) * 16 + 8, d2 = dx * dx + dy * dy, rr = (i64)r * 16;
            i64 edge = rr - isqrt(d2);                       /* distance to the rim, 1/16 pixel */
            if (edge <= 0) continue;
            i64 a = edge >= 16 ? 255 : edge * 255 / 16;
            i64 lx = dx + rr * 2 / 5, ly = dy + rr * 2 / 5, l = (lx * lx + ly * ly) * 256 / (rr * rr * 3);
            i64 k = max64(270 - l, 40), spec = l < 16 ? (16 - l) * 12 : 0;
            img->px[y * img->w + x] = (u32)(a << 24) | rgb(cr * k / 256 + spec, cg * k / 256 + spec, cb * k / 256 + spec);
        }
    return img;
}

/* a horizontally tiling silhouette layer: height map from a few sine waves */
static Image *make_layer(int w, int h, int base, int amp, int seed, u32 top, u32 bottom, int opaque_sky) {
    Image *img = image_new(w, h);
    for (int x = 0; x < w; x++) {
        i64 a = (i64)x * 1024 / w;
        i64 y0 = base + (fsin(a * 2 + seed) * amp + fsin(a * 5 + seed * 3) * amp / 3 + fsin(a * 11 + seed) * amp / 8) / FX;
        for (int y = 0; y < h; y++) {
            u32 *p = &img->px[y * w + x];
            if (y >= y0) *p = 0xFF000000u | gfx_lerp_color(top, bottom, y - y0, h - y0 + 1);
            else if (opaque_sky) *p = 0xFF000000u | gfx_lerp_color(0x0B0E24, 0x2A2F6A, y, h);
        }
    }
    img->opaque = opaque_sky;
    return img;
}

static void respawn(Sprite *s) {
    s->x = s->px = rand_range(0, 2000) * FP;
    s->y = s->py = rand_range(0, 1000) * FP;
    s->vx = -rand_range(80, 700);
    s->vy = rand_range(-300, 300);
    s->kind = (u8)rand_range(0, KINDS - 1);
}

static void init(void) {
    rand_seed(0x5B21);
    g3d_init();                                          /* only for the sine table */
    for (int i = 0; i < KINDS; i++) orbs[i] = make_orb(6 + i * 3, colors[i]);
    stars = make_layer(1024, 400, 330, 40, 0, 0x1A1F4A, 0x232A60, 1);
    for (int i = 0; i < 500; i++) {                      /* stars in the sky layer */
        int x = (int)rand_range(0, 1023), y = (int)rand_range(0, 300);
        stars->px[y * 1024 + x] = 0xFFFFFFFFu - (u32)rand_range(0, 0x404040);
    }
    mountains = make_layer(1024, 300, 120, 60, 200, 0x3B3F7A, 0x1E2148, 0);
    hills = make_layer(1024, 200, 90, 30, 500, 0x2B6F5B, 0x103028, 0);
    for (int i = 0; i < MAX_SPRITES; i++) respawn(&sprites[i]);
    const char *n = plat_arg("--sprites=");                /* --sprites=20000 */
    if (n) count = (int)clamp64(str_to_int(n), 0, MAX_SPRITES);
}

static void update(void) {
    pscroll = scroll;
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
    if (key_down(KEY_UP)) count = (int)min64(count + 250, MAX_SPRITES);
    if (key_down(KEY_DOWN)) count = (int)max64(count - 250, 0);
    if (key_down(KEY_RIGHT)) speed = min64(speed + 8, 40 * FP);
    if (key_down(KEY_LEFT)) speed = max64(speed - 8, 0);
    scroll += speed;
    i64 w = (i64)gfx_w * FP, h = (i64)gfx_h * FP;
    for (int i = 0; i < count; i++) {
        Sprite *s = &sprites[i];
        s->px = s->x;
        s->py = s->y;
        s->x += s->vx - speed / 2;
        s->y += s->vy;
        if (s->y < 0 || s->y > h) s->vy = -s->vy;
        if (s->x < -32 * FP) { s->x = s->px = w + rand_range(0, 64) * FP; }   /* wrap around */
        if (s->x > w + 64 * FP) s->x = s->px = w;
    }
}

/* draw a tiling layer scrolled by `offset` pixels, its bottom at `bottom` */
static void layer(const Image *img, i64 offset, int bottom) {
    int x = -(int)(offset % img->w);
    for (; x < gfx_w; x += img->w) gfx_sprite(img, x, bottom - img->h);
}

static void draw(void) {
    i64 sc = TOUGH_LERP(pscroll, scroll) / FP;
    gfx_clear(0x0B0E24);
    layer(stars, sc / 8, gfx_h - gfx_h / 4);
    layer(mountains, sc / 3, gfx_h - gfx_h / 8);
    layer(hills, sc, gfx_h);
    for (int i = 0; i < count; i++) {
        const Sprite *s = &sprites[i];
        const Image *img = orbs[s->kind];
        gfx_sprite(img, (int)(TOUGH_LERP(s->px, s->x) / FP) - img->w / 2, (int)(TOUGH_LERP(s->py, s->y) / FP) - img->h / 2);
    }
    int ts = (int)max64(gfx_h / 240, 2);
    gfx_text_shadow(14, 12, "TOUGH SPRITES", ts + 1, 0xFFFFFF);
    gfx_text_shadow(14, 14 + 6 * (ts + 1), "ALPHA BLENDING  /  PARALLAX  /  GPU OR SIMD ON ALL CORES", ts - 1, 0xDDE6FF);
    int y = tough_draw_stats(gfx_w - 92 * ts, 12, ts);
    int x = gfx_text_shadow(gfx_w - 92 * ts, y, "SPRITES ", ts, 0x9FB4CC);
    gfx_text_shadow(x, y, str_int(count), ts, 0xFFFFFF);
    const char *hint = "UP/DOWN: SPRITES  LEFT/RIGHT: SPEED  G: GPU/CPU  F: FPS LIMIT  +/-: RESOLUTION  F11: FULL SCREEN";
    gfx_text_shadow((gfx_w - gfx_text_width(hint, ts)) / 2, gfx_h - 8 * ts, hint, ts, 0xFFFFFF);
}

int tough_main(void) { return tough_run("Tough - Sprites", 640, 360, init, update, draw); }
