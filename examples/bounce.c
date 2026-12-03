/* Tough example: 2D bouncing balls.
 *   click - throw a new ball    space - make every ball jump    F - toggle 60 FPS limit
 *   R - reset                   +/- - resolution                 F11 - full screen */
#include "tough.h"

#define GRAVITY 52           /* FP units per step^2 */
#define BOUNCE 80            /* % of speed kept after hitting the ground */
#define MAXB 64

typedef struct { i64 x, y, vx, vy, r, px, py; u32 color; } Ball;   /* px, py: previous update */
static Ball balls[MAXB];
static int nballs;
static const u32 palette[7] = {0xD7263D, 0xF4E04D, 0x2EC4B6, 0x3A86FF, 0x8338EC, 0xFF006E, 0x8AC926};

static int floor_y(void) { return gfx_h - 42; }

static void spawn(i64 x, i64 y, i64 vx, i64 vy, i64 r) {
    if (nballs >= MAXB) return;
    Ball *b = &balls[nballs];
    b->x = b->px = x * FP; b->y = b->py = y * FP; b->vx = vx; b->vy = vy; b->r = r;
    b->color = palette[nballs % 7];
    nballs++;
}

static void reset(void) {
    nballs = 0;
    spawn(gfx_w / 2 - 140, 70, 430, 0, 34);
}

static void init(void) {
    rand_seed(0x70756768);
    reset();
}

static void collide(Ball *a, Ball *b) {
    i64 dx = b->x - a->x, dy = b->y - a->y, rs = (a->r + b->r) * FP, d2 = dx * dx + dy * dy;
    if (d2 >= rs * rs || d2 == 0) return;
    i64 d = isqrt(d2), nx = dx * 1024 / d, ny = dy * 1024 / d;      /* normal a -> b, scaled 1024 */
    i64 ma = a->r * a->r, mb = b->r * b->r, m = ma + mb, ov = rs - d;
    a->x -= nx * ov / 1024 * mb / m; a->y -= ny * ov / 1024 * mb / m;   /* push apart */
    b->x += nx * ov / 1024 * ma / m; b->y += ny * ov / 1024 * ma / m;
    i64 rv = ((b->vx - a->vx) * nx + (b->vy - a->vy) * ny) / 1024;
    if (rv < 0) {                                        /* approaching: restitution 0.85 */
        i64 imp = rv * 185 / 100;
        a->vx += imp * mb / m * nx / 1024; a->vy += imp * mb / m * ny / 1024;
        b->vx -= imp * ma / m * nx / 1024; b->vy -= imp * ma / m * ny / 1024;
    }
}

static void update(void) {
    for (int i = 0; i < nballs; i++) { balls[i].px = balls[i].x; balls[i].py = balls[i].y; }
    if (key_hit(KEY_R)) reset();
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
    if (mouse_hit()) spawn(mouse_x(), mouse_y(), rand_range(-900, 900), rand_range(-1400, -300), rand_range(12, 30));
    if (tough_shot && tough_ticks % 30 == 15)            /* the screenshot run throws balls by itself */
        spawn(rand_range(80, gfx_w - 80), 60, rand_range(-900, 900), rand_range(-600, 0), rand_range(12, 30));
    int jump = key_hit(KEY_SPACE);
    i64 ground = (i64)floor_y() * FP, right = (i64)gfx_w * FP;
    for (int i = 0; i < nballs; i++) {
        Ball *b = &balls[i];
        i64 r = b->r * FP;
        b->vy += GRAVITY;
        if (jump) b->vy -= 2700;
        b->x += b->vx;
        b->y += b->vy;
        if (b->y + r > ground) {
            b->y = ground - r;
            b->vy = -b->vy * BOUNCE / 100;
            if (b->vy > -2 * GRAVITY) b->vy = 0;
            b->vx = b->vx * 97 / 100;
        }
        if (b->y - r < 0) { b->y = r; b->vy = -b->vy; }
        if (b->x - r < 0) { b->x = r; b->vx = -b->vx * 85 / 100; }
        if (b->x + r > right) { b->x = right - r; b->vx = -b->vx * 85 / 100; }
    }
    for (int i = 0; i < nballs; i++)
        for (int j = i + 1; j < nballs; j++) collide(&balls[i], &balls[j]);
}

static void background(void) {
    int fy = floor_y(), w = gfx_w;
    gfx_vgradient(0, fy, 0x1B1F3B, 0x6A7FC1);
    gfx_circle(w * 3 / 16, fy + 150, 210, 0x39466F);    /* distant hills */
    gfx_circle(w * 47 / 64, fy + 190, 260, 0x334066);
    gfx_circle(w * 33 / 64, fy + 230, 220, 0x2D3A5E);
    for (int y = fy, row = 0; y < gfx_h; y += 14, row++)  /* checkered floor */
        for (int x = 0; x < w; x += 40)
            gfx_rect(x, y, 40, 14, ((x / 40) + row) & 1 ? 0x33253F : 0x3D2C4E);
    gfx_hline(0, w - 1, fy, 0x8A79B0);
}

static void draw(void) {
    background();
    int fy = floor_y();
    i64 bx[MAXB], by[MAXB];                              /* positions blended between updates */
    for (int i = 0; i < nballs; i++) {
        bx[i] = TOUGH_LERP(balls[i].px, balls[i].x) / FP;
        by[i] = TOUGH_LERP(balls[i].py, balls[i].y) / FP;
    }
    for (int i = 0; i < nballs; i++) {                   /* shadows first */
        Ball *b = &balls[i];
        i64 h = max64(fy - (by[i] + b->r), 0), rx = max64(b->r - h / 9, b->r / 3);
        gfx_shadow((int)bx[i], fy + 3, (int)rx, (int)(rx / 4 + 1), (int)max64(130 - h / 3, 30));
    }
    for (int i = 0; i < nballs; i++) gfx_ball((int)bx[i], (int)by[i], (int)balls[i].r, balls[i].color);
    gfx_text_shadow(14, 12, "TOUGH ENGINE", 3, 0xFFFFFF);
    gfx_text_shadow(14, 34, "FREESTANDING C  /  GPU OR ALL CORES  /  NO LIBC", 1, 0xB9C3F0);
    int y = tough_draw_stats(gfx_w - 184, 12, 2);
    int x = gfx_text_shadow(gfx_w - 184, y, "BALLS ", 2, 0x9FB4CC);
    gfx_text_shadow(x, y, str_int(nballs), 2, 0xFFFFFF);
    const char *hint = "CLICK: NEW BALL  SPACE: JUMP  G: GPU/CPU  F: FPS LIMIT  R: RESET";
    gfx_text_shadow((gfx_w - gfx_text_width(hint, 2)) / 2, gfx_h - 22, hint, 2, 0xD8D0F0);
}

int tough_main(void) {
    tough_set_pixel_scale(-1);       /* pixel art: start at 640x360 and scale that up to the window */
    return tough_run("Tough - Bouncing Ball", 640, 360, init, update, draw);
}
