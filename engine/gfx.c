/*
 * Tough 2D: a deferred, multi-core software renderer for a 32-bit 0xRRGGBB framebuffer.
 *
 * gfx_* calls only record commands. gfx_flush() sorts them into horizontal bands of
 * BAND_ROWS rows and hands the bands to every core (tough_parallel); each band runs its
 * commands in recorded order, clipped to its rows, so the result is identical to drawing
 * everything one by one, but no two threads ever touch the same pixel.
 *
 * With the GPU back end active, gfx_flush() instead walks the same queue once, in order: 2D commands
 * become quads (gpu_run at the end of this file) and runs of 3D meshes become instanced draws.
 */
#include "tough.h"

#define BAND_ROWS 8

typedef u32 v8u __attribute__((ext_vector_type(8), aligned(4)));   /* 8 pixels, unaligned access */

u32 *gfx_fb;
int gfx_w, gfx_h;
int gpu_atlas_fill;                  /* the GPU's code keeps it (tough.h) */

typedef struct { void (*exec)(const Band *, const void *); i32 ymin, ymax; u32 off; } Cmd;

static Cmd *cmds;
static int ncmds, cmd_cap;
static u8 *arena;
static usize arena_used, arena_cap;
static u32 *bin_start, *bin_items;
static usize bin_items_cap;
static int bin_cap;
static u8 scratch[1 << 16];          /* target for commands that are fully off-screen */
static void gpu_run(void);

static int bnd_on, bnd_x0, bnd_y0, bnd_x1, bnd_y1;   /* gfx_bounds_begin .. _end: the box round what is drawn */
static void bounds(int x0, int y0, int x1, int y1) {
    if (!bnd_on) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > gfx_w) x1 = gfx_w;
    if (y1 > gfx_h) y1 = gfx_h;
    if (x0 >= x1 || y0 >= y1) return;
    if (bnd_x0 >= bnd_x1) { bnd_x0 = x0; bnd_y0 = y0; bnd_x1 = x1; bnd_y1 = y1; return; }
    if (x0 < bnd_x0) bnd_x0 = x0;
    if (y0 < bnd_y0) bnd_y0 = y0;
    if (x1 > bnd_x1) bnd_x1 = x1;
    if (y1 > bnd_y1) bnd_y1 = y1;
}
void gfx_bounds_begin(void) { bnd_on = 1; bnd_x0 = bnd_y0 = bnd_x1 = bnd_y1 = 0; }
int gfx_bounds_end(int *x0, int *y0, int *x1, int *y1) {
    bnd_on = 0;
    *x0 = bnd_x0; *y0 = bnd_y0; *x1 = bnd_x1; *y1 = bnd_y1;
    return bnd_x0 < bnd_x1;
}

void gfx_init(int w, int h) {
    gfx_w = w;
    gfx_h = h;
    gfx_fb = plat_framebuffer();
}

int gfx_keep_old;
Image *gfx_old;

/* The frame takes another size: the window was resized, a phone was turned. What was drawn is lost with the
 * old memory, unless the game asked for it (gfx_keep_old): then the last frame is left in gfx_old. */
int gfx_resize(int w, int h) {
    if (w == gfx_w && h == gfx_h && gfx_fb) return 1;
    if (gfx_keep_old && gfx_fb && gfx_w > 0 && gfx_h > 0) {
        if (gfx_old) image_free(gfx_old);
        gfx_old = image_new(gfx_w, gfx_h);
        mem_copy(gfx_old->px, gfx_fb, (usize)gfx_w * gfx_h * 4);
        gfx_old->opaque = 1;
    }
    if (!plat_resize_framebuffer(w, h)) return 0;
    gfx_init(w, h);
    return 1;
}

/* ---------------------------------------------------------------- command queue */

static void *grow(void *old, usize old_size, usize new_size) {
    void *p = plat_alloc(new_size);
    if (old && p) mem_copy(p, old, old_size);
    return p;                        /* the old block is simply dropped; growth is rare */
}

void *gfx_cmd_push(void (*exec)(const Band *, const void *), int ymin, int ymax, usize size) {
    if (ymin < 0) ymin = 0;
    if (ymax >= gfx_h) ymax = gfx_h - 1;
    size = (size + 15) & ~(usize)15;
    if (ymin > ymax || size > sizeof scratch) return scratch;
    if (ncmds == cmd_cap) {
        int ncap = cmd_cap ? cmd_cap * 2 : 4096;
        cmds = grow(cmds, sizeof(Cmd) * (usize)cmd_cap, sizeof(Cmd) * (usize)ncap);
        cmd_cap = ncap;
    }
    if (arena_used + size > arena_cap) {
        usize ncap = arena_cap ? arena_cap * 2 : (1 << 20);
        while (ncap < arena_used + size) ncap *= 2;
        arena = grow(arena, arena_used, ncap);
        arena_cap = ncap;
    }
    Cmd *c = &cmds[ncmds++];
    c->exec = exec;
    c->ymin = ymin;
    c->ymax = ymax;
    c->off = (u32)arena_used;
    arena_used += size;
    return arena + c->off;
}

static void band_job(void *ctx, int i) {
    (void)ctx;
    Band b = {gfx_fb, gfx_w, i * BAND_ROWS, (int)min64((i + 1) * BAND_ROWS, gfx_h)};
    for (u32 k = bin_start[i]; k < bin_start[i + 1]; k++) {
        const Cmd *c = &cmds[bin_items[k]];
        c->exec(&b, arena + c->off);
    }
}

/* Images freed while commands are queued. A queued command holds only the image's address and the bands read
 * the pixels in gfx_flush(), so image_free() then keeps the image here until the queue has run. (A picture a
 * game remakes at another size in the middle of a frame was freed under its own queued sprite: on Android,
 * where memory goes back to the system at once, the band threads crashed on it.) */
static Image **dead;
static int ndead, dead_cap;
static int flushing;                 /* the program draws its queue (gfx_flush has run): only then is a free put off */

static void image_release(Image *img) {
    gpu_texture_free(img->gpu_tex);
    plat_free(img->px, (usize)img->w * img->h * 4);
    plat_free(img, sizeof *img);
}

static int dead_keep(Image *img) {
    if (ndead == dead_cap) {
        int ncap = dead_cap ? dead_cap * 2 : 64;
        Image **d = plat_alloc(sizeof *d * (usize)ncap);
        if (!d) return 0;
        if (dead) { mem_copy(d, dead, sizeof *d * (usize)ndead); plat_free(dead, sizeof *d * (usize)dead_cap); }
        dead = d;
        dead_cap = ncap;
    }
    dead[ndead++] = img;
    return 1;
}

static void dead_release(void) {
    for (int i = 0; i < ndead; i++) image_release(dead[i]);
    ndead = 0;
}

void gfx_flush(void) {
    flushing = 1;
    if (ncmds == 0) { dead_release(); g3d_frame_reset(); return; }
    if (tough_gpu) {
        gpu_run();
        ncmds = 0;
        arena_used = 0;
        dead_release();
        g3d_frame_reset();
        return;
    }
    int nb = (gfx_h + BAND_ROWS - 1) / BAND_ROWS;
    if (nb + 1 > bin_cap) {
        bin_cap = nb + 1;
        bin_start = plat_alloc(sizeof(u32) * (usize)bin_cap);
    }
    /* bin the commands by band: count, prefix sum, fill (keeps recorded order inside a band) */
    mem_set(bin_start, 0, sizeof(u32) * (usize)(nb + 1));
    usize total = 0;
    for (int k = 0; k < ncmds; k++) {
        int b0 = cmds[k].ymin / BAND_ROWS, b1 = cmds[k].ymax / BAND_ROWS;
        for (int b = b0; b <= b1; b++) bin_start[b + 1]++;
        total += (usize)(b1 - b0 + 1);
    }
    if (total > bin_items_cap) {
        bin_items_cap = total * 2;
        bin_items = plat_alloc(sizeof(u32) * bin_items_cap);
    }
    for (int b = 0; b < nb; b++) bin_start[b + 1] += bin_start[b];
    static u32 *fill;
    static int fill_cap;
    if (nb > fill_cap) { fill_cap = nb; fill = plat_alloc(sizeof(u32) * (usize)nb); }
    mem_copy(fill, bin_start, sizeof(u32) * (usize)nb);
    for (int k = 0; k < ncmds; k++)
        for (int b = cmds[k].ymin / BAND_ROWS; b <= cmds[k].ymax / BAND_ROWS; b++) bin_items[fill[b]++] = (u32)k;
    tough_parallel(band_job, 0, nb);
    ncmds = 0;
    arena_used = 0;
    dead_release();
    g3d_frame_reset();
}

/* ---------------------------------------------------------------- helpers */

u32 rgb(i64 r, i64 g, i64 b) {
    return (u32)(clamp64(r, 0, 255) << 16 | clamp64(g, 0, 255) << 8 | clamp64(b, 0, 255));
}

u32 gfx_lerp_color(u32 a, u32 b, i64 t, i64 tmax) {
    i64 ar = a >> 16 & 255, ag = a >> 8 & 255, ab = a & 255;
    i64 br = b >> 16 & 255, bg = b >> 8 & 255, bb = b & 255;
    return rgb(ar + (br - ar) * t / tmax, ag + (bg - ag) * t / tmax, ab + (bb - ab) * t / tmax);
}

static inline int row_lo(const Band *b, int y) { return y > b->y0 ? y : b->y0; }
static inline int row_hi(const Band *b, int y) { return y < b->y1 - 1 ? y : b->y1 - 1; }

static void fill_span(const Band *b, int y, int x0, int x1, u32 color) {
    if (x0 < 0) x0 = 0;
    if (x1 >= b->w) x1 = b->w - 1;
    if (x0 <= x1) mem_fill32(b->fb + y * b->w + x0, color, (usize)(x1 - x0 + 1));
}

/* ---------------------------------------------------------------- clear / copy / rect */

typedef struct { u32 color; } ClearCmd;
static void exec_clear(const Band *b, const void *p) {
    const ClearCmd *c = p;
    mem_fill32(b->fb + b->y0 * b->w, c->color, (usize)(b->y1 - b->y0) * b->w);
}
void gfx_clear(u32 color) {
    ClearCmd *c = gfx_cmd_push(exec_clear, 0, gfx_h - 1, sizeof *c);
    c->color = color;
}

typedef struct { const u32 *src; } CopyCmd;
static void exec_copy(const Band *b, const void *p) {
    const CopyCmd *c = p;
    mem_copy(b->fb + b->y0 * b->w, c->src + b->y0 * b->w, (usize)(b->y1 - b->y0) * b->w * 4);
}
void gfx_copy(const u32 *pixels) {
    CopyCmd *c = gfx_cmd_push(exec_copy, 0, gfx_h - 1, sizeof *c);
    c->src = pixels;
}

typedef struct { const u32 *src; i32 x, y, w, h; } BlitCmd;
static void exec_blit(const Band *b, const void *p) {
    const BlitCmd *c = p;
    int x0 = c->x > 0 ? c->x : 0, x1 = c->x + c->w < b->w ? c->x + c->w : b->w;
    if (x0 >= x1) return;
    for (int y = row_lo(b, c->y), y1 = row_hi(b, c->y + c->h - 1); y <= y1; y++)
        mem_copy(b->fb + y * b->w + x0, c->src + (usize)(y - c->y) * c->w + (x0 - c->x), (usize)(x1 - x0) * 4);
}
void gfx_blit(const u32 *pixels, int w, int h, int x, int y) {
    if (w <= 0 || h <= 0 || x >= gfx_w || x + w <= 0 || y >= gfx_h || y + h <= 0) return;
    bounds(x, y, x + w, y + h);
    BlitCmd *c = gfx_cmd_push(exec_blit, y, y + h - 1, sizeof *c);
    c->src = pixels; c->x = x; c->y = y; c->w = w; c->h = h;
}

typedef struct { i32 x, y, w, h; u32 color; } RectCmd;
static void exec_rect(const Band *b, const void *p) {
    const RectCmd *c = p;
    for (int y = row_lo(b, c->y), y1 = row_hi(b, c->y + c->h - 1); y <= y1; y++)
        fill_span(b, y, c->x, c->x + c->w - 1, c->color);
}
void gfx_rect(int x, int y, int w, int h, u32 color) {
    if (w <= 0 || h <= 0 || x >= gfx_w || x + w <= 0) return;
    bounds(x, y, x + w, y + h);
    RectCmd *c = gfx_cmd_push(exec_rect, y, y + h - 1, sizeof *c);
    c->x = x; c->y = y; c->w = w; c->h = h; c->color = color;
}
void gfx_hline(int x0, int x1, int y, u32 color) { gfx_rect(x0, y, x1 - x0 + 1, 1, color); }
void gfx_pixel(int x, int y, u32 color) { gfx_rect(x, y, 1, 1, color); }

typedef struct { i32 y0, y1; u32 top, bottom; } GradCmd;
static void exec_grad(const Band *b, const void *p) {
    const GradCmd *c = p;
    for (int y = row_lo(b, c->y0), y1 = row_hi(b, c->y1 - 1); y <= y1; y++)
        fill_span(b, y, 0, b->w - 1, gfx_lerp_color(c->top, c->bottom, y - c->y0, c->y1 - c->y0));
}
void gfx_vgradient(int y0, int y1, u32 top, u32 bottom) {
    if (y1 <= y0) return;
    bounds(0, y0, gfx_w, y1);
    GradCmd *c = gfx_cmd_push(exec_grad, y0, y1 - 1, sizeof *c);
    c->y0 = y0; c->y1 = y1; c->top = top; c->bottom = bottom;
}

/* ---------------------------------------------------------------- circles, shadows, balls */

typedef struct { i32 cx, cy, r; u32 color; } CircleCmd;
static void exec_circle(const Band *b, const void *p) {
    const CircleCmd *c = p;
    for (int y = row_lo(b, c->cy - c->r), y1 = row_hi(b, c->cy + c->r); y <= y1; y++) {
        i64 dy = y - c->cy;
        int hw = (int)isqrt((i64)c->r * c->r - dy * dy);
        fill_span(b, y, c->cx - hw, c->cx + hw, c->color);
    }
}
void gfx_circle(int cx, int cy, int r, u32 color) {
    if (r <= 0) return;
    bounds(cx - r, cy - r, cx + r + 1, cy + r + 1);
    CircleCmd *c = gfx_cmd_push(exec_circle, cy - r, cy + r, sizeof *c);
    c->cx = cx; c->cy = cy; c->r = r; c->color = color;
}

typedef struct { i32 cx, cy, rx, ry, alpha; } ShadowCmd;
static void exec_shadow(const Band *b, const void *p) {
    const ShadowCmd *c = p;
    u32 keep = (u32)(256 - c->alpha);
    for (int y = row_lo(b, c->cy - c->ry), y1 = row_hi(b, c->cy + c->ry); y <= y1; y++) {
        i64 dy = y - c->cy;
        int hw = (int)(c->rx * isqrt((i64)c->ry * c->ry - dy * dy) / c->ry);
        int x0 = (int)max64(c->cx - hw, 0), x1 = (int)min64(c->cx + hw, b->w - 1);
        for (u32 *q = b->fb + y * b->w + x0, *end = b->fb + y * b->w + x1; q <= end; q++) {
            u32 v = *q;
            *q = ((v & 0xFF00FF) * keep >> 8 & 0xFF00FF) | ((v & 0xFF00) * keep >> 8 & 0xFF00);
        }
    }
}
void gfx_shadow(int cx, int cy, int rx, int ry, int alpha) {
    if (rx <= 0 || ry <= 0) return;
    bounds(cx - rx, cy - ry, cx + rx + 1, cy + ry + 1);
    ShadowCmd *c = gfx_cmd_push(exec_shadow, cy - ry, cy + ry, sizeof *c);
    c->cx = cx; c->cy = cy; c->rx = rx; c->ry = ry; c->alpha = alpha;
}

static void exec_ball(const Band *b, const void *p) {
    const CircleCmd *c = p;
    int cx = c->cx, cy = c->cy, r = c->r;
    i64 cr = c->color >> 16 & 255, cg = c->color >> 8 & 255, cb = c->color & 255;
    i64 r2 = (i64)r * r, lx = cx - r * 2 / 5, ly = cy - r * 2 / 5, ll = r2 * 3, spec = r2 / 14 + 1;
    for (int y = row_lo(b, cy - r), y1 = row_hi(b, cy + r); y <= y1; y++) {
        i64 dy = y - cy, ey = y - ly;
        int hw = (int)isqrt(r2 - dy * dy);
        int x1 = (int)min64(cx + hw, b->w - 1);
        for (int x = (int)max64(cx - hw, 0); x <= x1; x++) {
            i64 ex = x - lx, dx = x - cx, d = ex * ex + ey * ey;
            i64 k = 270 - d * 230 / ll;
            k = k * (1024 - (dx * dx + dy * dy) * 380 / r2) >> 10;
            if (k < 28) k = 28;
            i64 rr = cr * k >> 8, gg = cg * k >> 8, bb = cb * k >> 8;
            if (d < spec) {
                i64 s = (spec - d) * 230 / spec;
                rr += s; gg += s; bb += s;
            }
            b->fb[y * b->w + x] = rgb(rr, gg, bb);
        }
    }
}
void gfx_ball(int cx, int cy, int r, u32 color) {
    if (r <= 0) return;
    bounds(cx - r, cy - r, cx + r + 1, cy + r + 1);
    CircleCmd *c = gfx_cmd_push(exec_ball, cy - r, cy + r, sizeof *c);
    c->cx = cx; c->cy = cy; c->r = r; c->color = color;
}

/* ---------------------------------------------------------------- sprites */

Image *image_new(int w, int h) {
    Image *img = plat_alloc(sizeof *img);
    img->w = w;
    img->h = h;
    img->px = plat_alloc((usize)w * h * 4);
    return img;
}

void image_free(Image *img) {
    if (!img) return;
    /* a queued command may still draw it; a program that never flushes (a windowless test) frees at once */
    if (flushing && ncmds > 0 && dead_keep(img)) return;
    image_release(img);
}

void image_capture(Image *img, int x, int y) {
    for (int j = 0; j < img->h; j++)
        for (int i = 0; i < img->w; i++) {
            int sx = x + i, sy = y + j;
            u32 c = sx >= 0 && sy >= 0 && sx < gfx_w && sy < gfx_h ? gfx_fb[sy * gfx_w + sx] : 0;
            img->px[j * img->w + i] = 0xFF000000u | (c & 0xFFFFFF);
        }
    img->opaque = 1;
}

static inline u32 blend(u32 s, u32 d) {
    u32 a = s >> 24;
    a += a >> 7;                                            /* 0..256 */
    u32 ia = 256 - a;
    return (((s & 0xFF00FF) * a + (d & 0xFF00FF) * ia) >> 8 & 0xFF00FF) |
           (((s & 0xFF00) * a + (d & 0xFF00) * ia) >> 8 & 0xFF00);
}

typedef struct { const Image *img; i32 x, y; } SpriteCmd;
static void exec_sprite(const Band *b, const void *p) {
    const SpriteCmd *c = p;
    const Image *img = c->img;
    int x0 = (int)max64(c->x, 0), x1 = (int)min64(c->x + img->w - 1, b->w - 1);
    if (x0 > x1) return;
    for (int y = row_lo(b, c->y), y1 = row_hi(b, c->y + img->h - 1); y <= y1; y++) {
        const u32 *s = img->px + (y - c->y) * img->w + (x0 - c->x);
        u32 *d = b->fb + y * b->w + x0;
        int n = x1 - x0 + 1;
        if (img->opaque) { mem_copy(d, s, (usize)n * 4); continue; }
        int i = 0;
        for (; i + 8 <= n; i += 8) {                         /* 8 pixels per step */
            v8u sv = *(const v8u *)(s + i), dv = *(v8u *)(d + i);
            v8u a = sv >> 24;
            a += a >> 7;
            v8u ia = 256 - a;
            *(v8u *)(d + i) = (((sv & 0xFF00FF) * a + (dv & 0xFF00FF) * ia) >> 8 & 0xFF00FF) |
                              (((sv & 0xFF00) * a + (dv & 0xFF00) * ia) >> 8 & 0xFF00);
        }
        for (; i < n; i++) d[i] = blend(s[i], d[i]);
    }
}
typedef struct { const Image *img; i32 x, y; u32 color; } TintCmd;
static void exec_sprite_tint(const Band *b, const void *p) {
    const TintCmd *c = p;
    const Image *img = c->img;
    int x0 = (int)max64(c->x, 0), x1 = (int)min64(c->x + img->w - 1, b->w - 1);
    if (x0 > x1) return;
    u32 ca = c->color >> 24, col = c->color & 0xFFFFFF;
    if (!ca) ca = 255;
    ca += ca >> 7;
    for (int y = row_lo(b, c->y), y1 = row_hi(b, c->y + img->h - 1); y <= y1; y++) {
        const u32 *s = img->px + (y - c->y) * img->w + (x0 - c->x);
        u32 *d = b->fb + y * b->w + x0;
        for (int i = 0; i <= x1 - x0; i++) {
            u32 a = (s[i] >> 24) * ca >> 8;
            if (!a) continue;
            a += a >> 7;
            u32 ia = 256 - a, dv = d[i];
            d[i] = 0xFF000000u | ((((col & 0xFF00FF) * a + (dv & 0xFF00FF) * ia) >> 8) & 0xFF00FF) |
                   ((((col & 0xFF00) * a + (dv & 0xFF00) * ia) >> 8) & 0xFF00);
        }
    }
}
void gfx_sprite_tint(const Image *img, int x, int y, u32 argb) {
    if (!img || x >= gfx_w || x + img->w <= 0) return;
    bounds(x, y, x + img->w, y + img->h);
    TintCmd *c = gfx_cmd_push(exec_sprite_tint, y, y + img->h - 1, sizeof *c);
    c->img = img; c->x = x; c->y = y; c->color = argb;
}

/* an image's alpha stretched over w x h, coloured: nearest here, smooth on the GPU */
typedef struct { const Image *img; i32 x, y, w, h; u32 color; } ScaledCmd;
static void exec_sprite_scaled(const Band *b, const void *p) {
    const ScaledCmd *c = p;
    const Image *img = c->img;
    int x0 = (int)max64(c->x, 0), x1 = (int)min64(c->x + c->w - 1, b->w - 1);
    if (x0 > x1 || c->w <= 0 || c->h <= 0) return;
    u32 ca = c->color >> 24, col = c->color & 0xFFFFFF;
    if (!ca) ca = 255;
    ca += ca >> 7;
    for (int y = row_lo(b, c->y), y1 = row_hi(b, c->y + c->h - 1); y <= y1; y++) {
        const u32 *s = img->px + (i64)(y - c->y) * img->h / c->h * img->w;
        u32 *d = b->fb + y * b->w;
        for (int x = x0; x <= x1; x++) {
            u32 a = (s[(i64)(x - c->x) * img->w / c->w] >> 24) * ca >> 8;
            if (!a) continue;
            a += a >> 7;
            u32 ia = 256 - a, dv = d[x];
            d[x] = 0xFF000000u | ((((col & 0xFF00FF) * a + (dv & 0xFF00FF) * ia) >> 8) & 0xFF00FF) |
                   ((((col & 0xFF00) * a + (dv & 0xFF00) * ia) >> 8) & 0xFF00);
        }
    }
}
void gfx_sprite_scaled(const Image *img, int x, int y, int w, int h, u32 argb) {
    if (!img || w <= 0 || h <= 0 || x >= gfx_w || x + w <= 0) return;
    bounds(x, y, x + w, y + h);
    ScaledCmd *c = gfx_cmd_push(exec_sprite_scaled, y, y + h - 1, sizeof *c);
    c->img = img; c->x = x; c->y = y; c->w = w; c->h = h; c->color = argb;
}

void gfx_sprite(const Image *img, int x, int y) {
    if (!img || x >= gfx_w || x + img->w <= 0) return;
    bounds(x, y, x + img->w, y + img->h);
    SpriteCmd *c = gfx_cmd_push(exec_sprite, y, y + img->h - 1, sizeof *c);
    c->img = img; c->x = x; c->y = y;
}

/* ---------------------------------------------------------------- 3x5 font, 5 rows of 3 bits */
#define G(a, b, c, d, e) (a << 12 | b << 9 | c << 6 | d << 3 | e)
static const u16 font_az[26] = {
    G(2,5,7,5,5), G(6,5,6,5,6), G(3,4,4,4,3), G(6,5,5,5,6), G(7,4,6,4,7), G(7,4,6,4,4), G(3,4,5,5,3),
    G(5,5,7,5,5), G(7,2,2,2,7), G(1,1,1,5,2), G(5,5,6,5,5), G(4,4,4,4,7), G(5,7,5,5,5), G(5,7,7,7,5),
    G(2,5,5,5,2), G(6,5,6,4,4), G(2,5,5,6,3), G(6,5,6,5,5), G(3,4,2,1,6), G(7,2,2,2,2), G(5,5,5,5,7),
    G(5,5,5,5,2), G(5,5,7,7,5), G(5,5,2,5,5), G(5,5,2,2,2), G(7,1,2,4,7)};
static const u16 font_09[10] = {
    G(7,5,5,5,7), G(2,6,2,2,7), G(6,1,2,4,7), G(6,1,2,1,6), G(5,5,7,1,1),
    G(7,4,6,1,6), G(3,4,7,5,7), G(7,1,2,2,2), G(7,5,7,5,7), G(7,5,7,1,6)};
static const char font_sym[] = ":.-!/+=(),'?%<>*#_;\"[]";
static const u16 font_symg[sizeof font_sym - 1] = {
    G(0,2,0,2,0), G(0,0,0,0,2), G(0,0,7,0,0), G(2,2,2,0,2), G(1,1,2,4,4), G(0,2,7,2,0), G(0,7,0,7,0),
    G(1,2,2,2,1), G(4,2,2,2,4), G(0,0,0,2,4), G(2,2,0,0,0), G(6,1,2,0,2), G(5,1,2,4,5), G(1,2,4,2,1),
    G(4,2,1,2,4), G(0,5,2,5,0), G(5,7,5,7,5), G(0,0,0,0,7), G(0,2,0,2,4), G(5,5,0,0,0), G(6,4,4,4,6),
    G(3,1,1,1,3)};
#undef G

static u16 glyph(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (c >= 'A' && c <= 'Z') return font_az[c - 'A'];
    if (c >= '0' && c <= '9') return font_09[c - '0'];
    for (int i = 0; font_sym[i]; i++)
        if (font_sym[i] == c) return font_symg[i];
    return 0;
}

typedef struct { i32 x, y, scale; u32 color; char text[]; } TextCmd;
static void exec_text(const Band *b, const void *p) {
    const TextCmd *c = p;
    int s = c->scale, x = c->x;
    for (const char *t = c->text; *t; t++, x += 4 * s) {
        u16 g = glyph(*t);
        if (!g) continue;
        for (int i = 0; i < 15; i++) {
            if (!(g >> (14 - i) & 1)) continue;
            int px = x + i % 3 * s, py = c->y + i / 3 * s;
            for (int y = row_lo(b, py), y1 = row_hi(b, py + s - 1); y <= y1; y++)
                fill_span(b, y, px, px + s - 1, c->color);
        }
    }
}

int gfx_text(int x, int y, const char *s, int scale, u32 color) {
    usize n = str_len(s);
    bounds(x, y, x + gfx_text_width(s, scale), y + 5 * scale);
    TextCmd *c = gfx_cmd_push(exec_text, y, y + 5 * scale - 1, sizeof *c + n + 1);
    c->x = x; c->y = y; c->scale = scale; c->color = color;
    mem_copy(c->text, s, n + 1);                            /* s may be a reused static buffer */
    return x + (int)n * 4 * scale;
}

int gfx_text_shadow(int x, int y, const char *s, int scale, u32 color) {
    gfx_text(x + scale, y + scale, s, scale, 0x101018);
    return gfx_text(x, y, s, scale, color);
}

int gfx_text_width(const char *s, int scale) { return (int)str_len(s) * 4 * scale - scale; }

int gfx_save_bmp(const char *path) {
    if (tough_gpu) gpu_readback(gfx_fb, gfx_w, gfx_h);
    usize row = (usize)gfx_w * 4, size = 54 + row * gfx_h;
    u8 *b = (u8 *)plat_alloc(size);
    if (!b) return 0;
    u32 hdr[13] = {(u32)size, 0, 54, 40, (u32)gfx_w, (u32)gfx_h, 1 | 32 << 16, 0, (u32)(row * gfx_h), 2835, 2835, 0, 0};
    b[0] = 'B';
    b[1] = 'M';
    mem_copy(b + 2, hdr, sizeof hdr);
    for (int y = 0; y < gfx_h; y++) mem_copy(b + 54 + (gfx_h - 1 - y) * row, gfx_fb + y * gfx_w, row);
    return plat_write_file(path, b, size);
}

/* ---------------------------------------------------------------- liquid glass (gfx_glass)
 * The CPU's: no blur and no bend (a band of rows cannot look at the rows of another), but the same colour, the
 * same light on the rim and the same shade inside: what the GPU's shader does, less the lens. */
typedef struct { f32 x, y, w, h, r, press; u32 tint; i32 flags; } GlassCmd;
f32 gfx_glass_light[2] = {-0.55f, -0.83f};
static f32 glass_sdf(f32 px, f32 py, f32 hw, f32 hh, f32 r, f32 *nx, f32 *ny) {   /* <0 inside; the outward normal */
    f32 ax = px < 0 ? -px : px, ay = py < 0 ? -py : py;
    f32 qx = ax - (hw - r), qy = ay - (hh - r), d;
    if (qx > 0 || qy > 0) {
        f32 mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0, l = tough_sqrtf(mx * mx + my * my);
        d = l - r;
        *nx = l > 1e-4f ? mx / l : 0; *ny = l > 1e-4f ? my / l : 1;
        if (qx > 0 && qy <= 0) { *nx = 1; *ny = 0; } else if (qy > 0 && qx <= 0) { *nx = 0; *ny = 1; }
    } else { d = (qx > qy ? qx : qy) - r; if (qx > qy) { *nx = 1; *ny = 0; } else { *nx = 0; *ny = 1; } }
    if (px < 0) *nx = -*nx;
    if (py < 0) *ny = -*ny;
    return d;
}
static f32 clamp01(f32 v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static void exec_glass(const Band *b, const void *p) {
    const GlassCmd *g = p;
    f32 hw = g->w * 0.5f, hh = g->h * 0.5f, cx = g->x + hw, cy = g->y + hh;
    f32 r = g->r < hw ? g->r : hw; if (r > hh) r = hh; if (r < 0) r = 0;
    f32 size = 2 * (hw < hh ? hw : hh), bw = 0.2f * size;
    f32 tr = (g->tint >> 16 & 255) / 255.0f, tg = (g->tint >> 8 & 255) / 255.0f, tb = (g->tint & 255) / 255.0f, ta = (g->tint >> 24) / 255.0f;
    int frosted = g->flags & GLASS_FROSTED, solid = g->flags & GLASS_SOLID, contrast = g->flags & GLASS_CONTRAST;
    f32 lx = gfx_glass_light[0], ly = gfx_glass_light[1];
    int x0 = (int)max64((i64)g->x - 1, 0), x1 = (int)min64((i64)(g->x + g->w) + 1, b->w - 1);
    for (int y = row_lo(b, (int)g->y - 1), y1 = row_hi(b, (int)(g->y + g->h) + 1); y <= y1; y++) {
        u32 *row = b->fb + y * b->w;
        for (int x = x0; x <= x1; x++) {
            f32 nx, ny, d = glass_sdf(x + 0.5f - cx, y + 0.5f - cy, hw, hh, r, &nx, &ny);
            f32 cover = clamp01(0.5f - d / 1.5f);
            if (cover <= 0) continue;
            u32 v = row[x];
            f32 cr = (v >> 16 & 255) / 255.0f, cg = (v >> 8 & 255) / 255.0f, cb = (v & 255) / 255.0f;
            f32 lum = 0.2126f * cr + 0.7152f * cg + 0.0722f * cb;
            f32 e = clamp01(-d / (bw > 1 ? bw : 1));                     /* 0 at the rim, 1 inside the bezel */
            if (frosted) {                                                /* content: darkened, no lens */
                cr = cr * 0.5f + 0.11f * 0.5f + 0.03f; cg = cg * 0.5f + 0.14f * 0.5f + 0.03f; cb = cb * 0.5f + 0.21f * 0.5f + 0.03f;
                if (solid) { cr += (0.11f - cr) * 0.6f; cg += (0.14f - cg) * 0.6f; cb += (0.21f - cb) * 0.6f; }
                if (-d < 1.5f) { f32 h = 0.10f + 0.12f * (ny < 0 ? -ny : 0); cr += h; cg += h; cb += h; }
            } else {
                cr = lum + (cr - lum) * 1.35f; cg = lum + (cg - lum) * 1.35f; cb = lum + (cb - lum) * 1.35f;
                f32 veil = 0.08f * (1 - lum) + 0.10f;                    /* no blur here: a little more veil instead */
                cr += (1 - cr) * veil; cg += (1 - cg) * veil; cb += (1 - cb) * veil;
                f32 pull = lum > 0.55f ? (lum - 0.55f) * 0.9f : 0;      /* bright behind: toward the middle */
                cr -= cr * pull * 0.5f; cg -= cg * pull * 0.5f; cb -= cb * pull * 0.5f;
                f32 k = 0.95f + 0.2f * lum, m = 0.86f * ta;
                cr += (tr * k - cr) * m; cg += (tg * k - cg) * m; cb += (tb * k - cb) * m;
                if (solid || contrast) {
                    f32 f = contrast ? 0.9f : 0.75f, br = ta > 0 ? tr : 0.13f, bg = ta > 0 ? tg : 0.15f, bb2 = ta > 0 ? tb : 0.21f;
                    cr += (br - cr) * f; cg += (bg - cg) * f; cb += (bb2 - cb) * f;
                }
                f32 slope = e < 1 ? 1 - e : 0, nz = 1 / tough_sqrtf(1 + slope * slope * 4);
                f32 f1 = 1 - nz, fres = f1 * f1 * f1 * f1 * 0.5f * (1 + 0.5f * g->press);
                f32 dl = nx * lx + ny * ly;
                f32 spec = fres * ((dl > 0 ? dl : 0) + (dl < 0 ? -dl : 0) * 0.25f + 0.15f);
                cr += spec; cg += spec; cb += spec;
                if (-d < 1.5f && ny < -0.2f) { f32 h = 0.3f * -ny; cr += (1 - cr) * h; cg += (1 - cg) * h; cb += (1 - cb) * h; }
                f32 away = clamp01(((x - cx) / hw * -lx + (y - cy) / hh * -ly) * 0.5f + 0.5f);
                f32 shade = 1 - 0.12f * away;
                cr *= shade; cg *= shade; cb *= shade;
                f32 glow = 0.25f * g->press;
                cr += glow; cg += glow; cb += glow;
                if (contrast && -d < 2) { cr += (1 - cr) * 0.8f; cg += (1 - cg) * 0.8f; cb += (1 - cb) * 0.8f; }
            }
            u32 R = (u32)(clamp01(cr) * 255 + 0.5f), G = (u32)(clamp01(cg) * 255 + 0.5f), B = (u32)(clamp01(cb) * 255 + 0.5f);
            if (cover < 1) {
                u32 k = (u32)(cover * 256);
                R = ((v >> 16 & 255) * (256 - k) + R * k) >> 8; G = ((v >> 8 & 255) * (256 - k) + G * k) >> 8; B = ((v & 255) * (256 - k) + B * k) >> 8;
            }
            row[x] = R << 16 | G << 8 | B;
        }
    }
}
void gfx_glass(f32 x, f32 y, f32 w, f32 h, f32 r, u32 tint, f32 press, int flags) {
    if (w <= 0 || h <= 0) return;
    bounds((int)x, (int)y, (int)(x + w) + 1, (int)(y + h) + 1);
    GlassCmd *g = gfx_cmd_push(exec_glass, (int)y - 1, (int)(y + h) + 1, sizeof *g);
    g->x = x; g->y = y; g->w = w; g->h = h; g->r = r; g->tint = tint; g->press = press < 0 ? 0 : press > 1 ? 1 : press; g->flags = flags;
}
static void exec_glass_refresh(const Band *b, const void *p) { (void)b; (void)p; }
void gfx_glass_refresh(void) { gfx_cmd_push(exec_glass_refresh, 0, 0, 4); }

/* ---------------------------------------------------------------- GPU translation */

static GpuQuadVertex *qv;
static int nqv, qcap;

static u32 rgba8(u32 c, u32 a) { return (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16 | a << 24; }

/* one quad as two triangles; (cx, cy) is the shape centre and (rw, rh) its radii, for the round modes */
static void quad(f32 x0, f32 y0, f32 x1, f32 y1, u32 top, u32 bottom, f32 u0, f32 v0, f32 u1, f32 v1,
                 f32 cx, f32 cy, f32 rw, f32 rh, u32 mode) {
    if (nqv + 6 > qcap) {
        int ncap = qcap ? qcap * 2 : 8192;
        GpuQuadVertex *n = plat_alloc(sizeof(GpuQuadVertex) * (usize)ncap);
        if (qv) {
            mem_copy(n, qv, sizeof(GpuQuadVertex) * (usize)nqv);
            plat_free(qv, sizeof(GpuQuadVertex) * (usize)qcap);
        }
        qv = n;
        qcap = ncap;
    }
    GpuQuadVertex c[4] = {{x0, y0, u0, v0, x0 - cx, y0 - cy, rw, rh, top, mode},
                          {x1, y0, u1, v0, x1 - cx, y0 - cy, rw, rh, top, mode},
                          {x0, y1, u0, v1, x0 - cx, y1 - cy, rw, rh, bottom, mode},
                          {x1, y1, u1, v1, x1 - cx, y1 - cy, rw, rh, bottom, mode}};
    GpuQuadVertex *o = qv + nqv;
    o[0] = c[0]; o[1] = c[1]; o[2] = c[2];
    o[3] = c[1]; o[4] = c[3]; o[5] = c[2];
    nqv += 6;
}

static void solid(f32 x0, f32 y0, f32 x1, f32 y1, u32 color) {
    u32 c = rgba8(color, 255);
    quad(x0, y0, x1, y1, c, c, 0, 0, 0, 0, 0, 0, 1, 1, 0);
}

static void qflush(void) {
    gpu_quads(qv, nqv);
    nqv = 0;
}

static void gpu_text(const TextCmd *c) {
    int s = c->scale, x = c->x;
    for (const char *t = c->text; *t; t++, x += 4 * s) {
        u16 g = glyph(*t);
        for (int i = 0; i < 15; i++)
            if (g >> (14 - i) & 1) {
                f32 px = (f32)(x + i % 3 * s), py = (f32)(c->y + i / 3 * s);
                solid(px, py, px + s, py + s, c->color);
            }
    }
}

/* ---------------------------------------------------------------- the frame's 3D, batched
 * Every mesh command of the frame is looked at once. Inside each run of consecutive mesh commands (2D
 * commands between runs keep their place) the commands are grouped by mesh, and each group becomes one
 * instanced draw per pass: the two shadow cascades (only what reaches into each), the frame, and, held
 * back to the end, the sea and the glass. All the instances of all the passes go to the GPU in one
 * upload; each draw picks its part of it. */
typedef struct { const Mesh *mesh; const MeshParts *parts; i32 n[3], at[3], fill[3], pd[3], npd[3]; } Group;   /* [0] the frame, [1..2] the cascades */
typedef struct { u32 first, count; i32 inst; } PartDraw;   /* a run of a big mesh's parts: indices, the instance */
typedef struct { const Mesh *mesh; u32 run; i32 group; } GroupSlot;

static Group *groups;
static int ngroups, groups_cap;
static i32 *cmd_group;                       /* per command: its group, -1 for 2D */
static u8 *cmd_shadow;                       /* per command: bit c - it reaches into cascade c */
static int cmd_info_cap;
static GroupSlot *gslots;                    /* mesh -> group, open addressing; `run` tells which run filled it */
static u32 gslot_mask, run_serial;
static i32 *run_group0;                      /* each run: its first group */
static int nruns, runs_cap;
static GpuInstance *frame_inst;
static int frame_inst_cap;
static i32 *late_water, *late_glass;         /* groups drawn after everything else */
static u8 *inst_bits;                        /* per frame instance: the cascades it reaches */
static int inst_bits_cap;
static PartDraw *pdraws;                     /* the big meshes' draws, group by group, pass by pass */
static int npdraws, pdraws_cap;
static int nlate_water, nlate_glass;

static void *grow_to(void *p, int *cap, int need, usize item) {
    if (need <= *cap) return p;
    int ncap = *cap ? *cap : 256;
    while (ncap < need) ncap *= 2;
    void *n = plat_alloc(item * (usize)ncap);
    if (p) {
        mem_copy(n, p, item * (usize)*cap);
        plat_free(p, item * (usize)*cap);
    }
    *cap = ncap;
    return n;
}

static int group_of(const Mesh *m) {
    u32 h = (u32)(((usize)m >> 4) * 0x9E3779B1u) & gslot_mask;
    for (;; h = (h + 1) & gslot_mask) {
        GroupSlot *s = &gslots[h];
        if (s->run != run_serial) {                      /* empty in this run: a new group */
            groups = grow_to(groups, &groups_cap, ngroups + 1, sizeof *groups);
            mem_set(&groups[ngroups], 0, sizeof *groups);
            groups[ngroups].mesh = m;
            groups[ngroups].parts = g3d_mesh_parts(m);
            s->mesh = m;
            s->run = run_serial;
            s->group = ngroups;
            return ngroups++;
        }
        if (s->mesh == m) return s->group;
    }
}

/* group the frame's mesh commands, count what each pass draws, and send all the instances up */
static void batch_frame(int shadows, int lights) {
    if (ncmds > cmd_info_cap) {                           /* per command: its group and cascades */
        if (cmd_group) { plat_free(cmd_group, sizeof *cmd_group * (usize)cmd_info_cap); plat_free(cmd_shadow, (usize)cmd_info_cap); }
        cmd_info_cap = ncmds * 2;
        cmd_group = plat_alloc(sizeof *cmd_group * (usize)cmd_info_cap);
        cmd_shadow = plat_alloc((usize)cmd_info_cap);
    }
    u32 want = 64;
    while (want < (u32)ncmds * 2) want *= 2;
    if (want > gslot_mask + 1) {                          /* the table: at least twice the commands */
        if (gslots) plat_free(gslots, sizeof *gslots * (usize)(gslot_mask + 1));
        gslots = plat_alloc(sizeof *gslots * (usize)want);
        gslot_mask = want - 1;
        run_serial = 0;
    }
    ngroups = nruns = 0;
    run_group0 = grow_to(run_group0, &runs_cap, 2, sizeof *run_group0);   /* room for the end mark, runs or not */
    int prev_mesh = 0;
    for (int k = 0; k < ncmds; k++) {
        if (cmds[k].exec != g3d_exec_gpu_mesh) { cmd_group[k] = -1; prev_mesh = 0; continue; }
        GpuMeshCmd *c = (GpuMeshCmd *)(arena + cmds[k].off);
        if (!prev_mesh) {                                 /* a new run */
            run_group0 = grow_to(run_group0, &runs_cap, nruns + 2, sizeof *run_group0);
            run_group0[nruns++] = ngroups;
            if (++run_serial == 0) {                      /* wrapped: forget every slot */
                mem_set(gslots, 0, sizeof *gslots * (usize)(gslot_mask + 1));
                run_serial = 1;
            }
            prev_mesh = 1;
        }
        if (lights) g3d_light_mask(c);
        int g = cmd_group[k] = group_of(c->mesh);
        groups[g].n[0]++;
        u8 bits = 0;
        if (shadows) bits = (u8)(g3d_shadow_wants(c, 0) | g3d_shadow_wants(c, 1) << 1);
        cmd_shadow[k] = bits;
        if (groups[g].parts) continue;                    /* big: its parts are picked pass by pass below */
        groups[g].n[1] += bits & 1;
        groups[g].n[2] += bits >> 1;
    }
    run_group0[nruns] = ngroups;
    int at = 0;                                           /* the cascades' instances first, then the frame's */
    for (int p = 1; p <= 3; p++)
        for (int g = 0; g < ngroups; g++) {
            int pass = p % 3;
            groups[g].at[pass] = at;
            at += groups[g].n[pass];
        }
    frame_inst = grow_to(frame_inst, &frame_inst_cap, at, sizeof *frame_inst);
    inst_bits = grow_to(inst_bits, &inst_bits_cap, at, 1);
    for (int k = 0; k < ncmds; k++) {
        int g = cmd_group[k];
        if (g < 0) continue;
        const GpuInstance *in = &((const GpuMeshCmd *)(arena + cmds[k].off))->inst;
        Group *G = &groups[g];
        inst_bits[G->at[0] + G->fill[0]] = cmd_shadow[k];
        frame_inst[G->at[0] + G->fill[0]++] = *in;
        if (G->parts) continue;
        if (cmd_shadow[k] & 1) frame_inst[G->at[1] + G->fill[1]++] = *in;
        if (cmd_shadow[k] & 2) frame_inst[G->at[2] + G->fill[2]++] = *in;
    }
    npdraws = 0;                                          /* the big meshes: for each pass, the parts it sees */
    for (int g = 0; g < ngroups; g++) {
        Group *G = &groups[g];
        if (!G->parts) continue;
        const MeshParts *P = G->parts;
        for (int pass = 0; pass < 3; pass++) {
            G->pd[pass] = npdraws;
            for (int i = G->at[0]; i < G->at[0] + G->n[0]; i++) {
                int want = pass == 0 ? 1 : (inst_bits[i] >> (pass - 1) & 1) << pass;
                if (!want) continue;
                f32 sc = g3d_inst_scale(&frame_inst[i]);
                int open = 0;
                for (int q = 0; q < P->n; q++) {
                    const MeshPart *pt = &P->part[q];
                    if (!g3d_sphere_passes(&frame_inst[i], pt->c, pt->r * sc, want)) { open = 0; continue; }
                    if (open) { pdraws[npdraws - 1].count += pt->count * 3; continue; }   /* the parts lie one after another */
                    pdraws = grow_to(pdraws, &pdraws_cap, npdraws + 1, sizeof *pdraws);
                    pdraws[npdraws++] = (PartDraw){pt->first * 3, pt->count * 3, i};
                    open = 1;
                }
            }
            G->npd[pass] = npdraws - G->pd[pass];
        }
    }
    gpu_instances(frame_inst, at);
}

/* a group in a pass: one instanced draw, or a big mesh's visible parts */
static void draw_group(int g, int pass) {
    const Group *G = &groups[g];
    if (!G->parts) { gpu_mesh_draw((Mesh *)G->mesh, G->at[pass], G->n[pass]); return; }
    for (int i = G->pd[pass]; i < G->pd[pass] + G->npd[pass]; i++)
        gpu_mesh_draw_part((Mesh *)G->mesh, pdraws[i].first, pdraws[i].count, pdraws[i].inst);
}

/* one run's groups for the frame; the sea and the glass are kept for the end */
static void draw_run(int r) {
    for (int g = run_group0[r]; g < run_group0[r + 1]; g++) {
        const Group *G = &groups[g];
        u32 mat = G->mesh->material & 255;
        if (mat == MAT_WATER) { late_water[nlate_water++] = g; continue; }
        if (mat == MAT_GLASS || mat >= MAT_GLOW_ADD) { late_glass[nlate_glass++] = g; continue; }   /* glass, glow: blended, last */
        draw_group(g, 0);
    }
}

/* A 256² toroidal noise table. The other channel is the next depth slice.
 * Bilinear filtering plus one blend gives a continuous 3D sample. The extra row
 * and column keep the footprint inside this image even at the wrapping seam. */
int gpu_volume_ready;
static Image *cloud_noise;
static u32 noise_byte(u32 x, u32 y) {
    u32 h = (x & 255) + ((y & 255) << 8) + 1;
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return h >> 24;
}
static u32 cover_byte(f32 v) { return v <= 0 ? 0 : v >= 1 ? 255 : (u32)(v*255+0.5f); }
static void exec_clouds(const Band *b, const void *a) { (void)b; (void)a; }
static f32 cloud_wind[4];
static int cloud_quality;
int g3d_clouds(f32 low, f32 mid, f32 high, f32 rain, f32 wind_x, f32 wind_z, f32 day, f32 dusk, int quality) {
    if (!tough_gpu || !gpu_volume_ready || quality < 1) return 0;
    if (!cloud_noise) {
        cloud_noise = image_new(257, 257);
        if (!cloud_noise) return 0;
        for (u32 y = 0; y <= 256; y++) for (u32 x = 0; x <= 256; x++)
            cloud_noise->px[y*257+x] = 0xff000000u | noise_byte(x,y) << 16 | noise_byte(x+37,y+17) << 8;
    }
    cloud_wind[0] = wind_x; cloud_wind[1] = wind_z; cloud_wind[2] = day; cloud_wind[3] = dusk;
    cloud_quality = quality;
    u32 *cover = gfx_cmd_push(exec_clouds, 0, gfx_h-1, sizeof *cover);
    *cover = cover_byte(low) | cover_byte(mid)<<8 | cover_byte(high)<<16 | cover_byte(rain)<<24;
    return 1;
}

static void gpu_run(void) {
    GpuParams p;
    g3d_gpu_params(&p);
    p.cloud_eye[3] = (f32)cloud_quality;
    mem_copy(p.cloud_wind, cloud_wind, sizeof cloud_wind);
    cloud_quality = 0;
    int shadows = p.shadows > 0.5f && gpu_shadows_ready();
    batch_frame(shadows, p.nl[0] > 0.5f);
    static int late_cap;
    if (ngroups > late_cap) {                             /* room for every group in the late lists */
        if (late_water) { plat_free(late_water, sizeof(i32) * (usize)late_cap); plat_free(late_glass, sizeof(i32) * (usize)late_cap); }
        late_cap = ngroups * 2;
        late_water = plat_alloc(sizeof(i32) * (usize)late_cap);
        late_glass = plat_alloc(sizeof(i32) * (usize)late_cap);
    }
    nlate_water = nlate_glass = 0;
    gpu_frame(gfx_w, gfx_h, &p);
    if (shadows)                                          /* the sun's view first, both cascades */
        for (int c = 0; c < 2; c++) {
            gpu_shadow_begin(c);
            for (int g = 0; g < ngroups; g++) draw_group(g, c + 1);
            gpu_shadow_end();
        }
    gpu_mark(GPU_SHADOW);
    const f32 W = (f32)gfx_w, H = (f32)gfx_h;
    const u32 white = 0xFFFFFFFFu;
    int run = 0, backdrop_done = 0, backdrop_ok = 0;
    for (int k = 0; k < ncmds;) {
        const Cmd *c = &cmds[k];
        const void *a = arena + c->off;
        void (*e)(const Band *, const void *) = c->exec;
        if (e == g3d_exec_gpu_mesh) {
            qflush();
            draw_run(run++);
            while (k < ncmds && cmds[k].exec == g3d_exec_gpu_mesh) k++;
            if (run == nruns) gpu_mark(GPU_SCENE);
            if (run == nruns && nlate_water) {                           /* the 3D is done: now the sea */
                int ok = gpu_water_begin();
                if (ok == 2) {                                           /* its depth alone first: */
                    for (int i = 0; i < nlate_water; i++) draw_group(late_water[i], 0);
                    gpu_water_shade();                                   /* then coloured once a pixel */
                }
                for (int i = 0; i < nlate_water; i++) draw_group(late_water[i], 0);
                if (ok) gpu_water_end();
                nlate_water = 0;
                gpu_mark(GPU_WATER);
            }
            if (run == nruns && nlate_glass) {                           /* ... and last the glass */
                gpu_glass_begin();
                for (int i = 0; i < nlate_glass; i++) draw_group(late_glass[i], 0);
                gpu_glass_end();
                nlate_glass = 0;
                gpu_mark(GPU_GLASS);
            }
            if (run == nruns) gpu_scene_end();                           /* the 3D done: its light to the screen's */
            continue;
        }
        if (e == exec_clear) solid(0, 0, W, H, ((const ClearCmd *)a)->color);
        else if (e == exec_copy) {
            qflush();
            gpu_screen_image(((const CopyCmd *)a)->src, gfx_w, gfx_h);
            quad(0, 0, W, H, white, white, 0, 0, 1, 1, 0, 0, 1, 1, 5);
            qflush();
        } else if (e == exec_blit) {                                    /* the same way, any size, anywhere */
            const BlitCmd *o = a;
            qflush();
            gpu_screen_image(o->src, o->w, o->h);
            quad((f32)o->x, (f32)o->y, (f32)(o->x + o->w), (f32)(o->y + o->h), white, white, 0, 0, 1, 1, 0, 0, 1, 1, 5);
            qflush();
        } else if (e == exec_rect) {
            const RectCmd *r = a;
            solid((f32)r->x, (f32)r->y, (f32)(r->x + r->w), (f32)(r->y + r->h), r->color);
        } else if (e == exec_grad) {
            const GradCmd *g = a;
            quad(0, (f32)g->y0, W, (f32)g->y1, rgba8(g->top, 255), rgba8(g->bottom, 255), 0, 0, 0, 0, 0, 0, 1, 1, 0);
        } else if (e == exec_clouds) {
            f32 x, y, x1, y1;
            if (gpu_image(cloud_noise, &x, &y, &x1, &y1)) {
                u32 cover = *(const u32 *)a;
                f32 bottom = H * (0.5f + 0.5f*p.fy*p.vi1[2] / (p.vi1[1] > 0.001f ? p.vi1[1] : 0.001f));
                if (bottom > H) bottom = H;
                if (bottom > 0) quad(0, 0, W, bottom, cover, cover, x, y, x, y, 0, 0, (x1-x)/257, (y1-y)/257, 8);
            }
        } else if (e == exec_circle || e == exec_ball) {
            const CircleCmd *o = a;
            f32 r = (f32)o->r, cx = (f32)o->cx + 0.5f, cy = (f32)o->cy + 0.5f;
            u32 col = rgba8(o->color, 255);
            quad(cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, col, col, 0, 0, 0, 0, cx, cy, r + 0.5f, r + 0.5f,
                 e == exec_ball ? 4 : 2);
        } else if (e == exec_shadow) {
            const ShadowCmd *o = a;
            f32 cx = (f32)o->cx + 0.5f, cy = (f32)o->cy + 0.5f, rx = (f32)o->rx + 0.5f, ry = (f32)o->ry + 0.5f;
            u32 col = rgba8(0, (u32)clamp64(o->alpha * 255 / 256, 0, 255));
            quad(cx - rx - 1, cy - ry - 1, cx + rx + 1, cy + ry + 1, col, col, 0, 0, 0, 0, cx, cy, rx, ry, 3);
        } else if (e == exec_sprite) {
            const SpriteCmd *o = a;
            f32 u0, v0, u1, v1;
            Image *img = (Image *)o->img;
            if (gpu_image(img, &u0, &v0, &u1, &v1))
                quad((f32)o->x, (f32)o->y, (f32)(o->x + img->w), (f32)(o->y + img->h), white, white, u0, v0, u1, v1,
                     0, 0, 1, 1, 1);
        } else if (e == exec_sprite_tint) {                                    /* the image's alpha, coloured */
            const TintCmd *o = a;
            f32 u0, v0, u1, v1;
            Image *img = (Image *)o->img;
            u32 al = o->color >> 24;
            u32 col = rgba8(o->color & 0xFFFFFF, al ? al : 255);
            if (gpu_image(img, &u0, &v0, &u1, &v1))
                quad((f32)o->x, (f32)o->y, (f32)(o->x + img->w), (f32)(o->y + img->h), col, col, u0, v0, u1, v1,
                     0, 0, 1, 1, 6);
        } else if (e == exec_sprite_scaled) {                                  /* the same, stretched, sampled smoothly */
            const ScaledCmd *o = a;
            f32 u0, v0, u1, v1;
            Image *img = (Image *)o->img;
            u32 al = o->color >> 24;
            u32 col = rgba8(o->color & 0xFFFFFF, al ? al : 255);
            if (gpu_image(img, &u0, &v0, &u1, &v1)) {
                /* A bilinear tap at a magnified edge would otherwise reach into
                 * a neighbouring atlas cell. Keep 1:1 and reduced images exact. */
                f32 du = o->w > img->w ? (u1-u0)*0.5f*(1.0f/img->w - 1.0f/o->w) : 0;
                f32 dv = o->h > img->h ? (v1-v0)*0.5f*(1.0f/img->h - 1.0f/o->h) : 0;
                quad((f32)o->x, (f32)o->y, (f32)(o->x + o->w), (f32)(o->y + o->h), col, col, u0+du, v0+dv, u1-du, v1-dv,
                     0, 0, 1, 1, 7);
            }
        } else if (e == exec_glass) {
            const GlassCmd *o = a;
            if (!backdrop_done) { qflush(); backdrop_ok = gpu_backdrop(); backdrop_done = 1; }
            f32 hw = o->w * 0.5f, hh = o->h * 0.5f, r = o->r;
            if (r > hw) r = hw;
            if (r > hh) r = hh;
            u32 col = rgba8(o->tint & 0xFFFFFF, o->tint >> 24);
            int fl = o->flags | (backdrop_ok ? 0 : 32);                 /* 32: no copy of the frame (frosted tint only) */
            f32 code = (f32)fl + 0.05f + o->press * 0.85f;
            quad(o->x - 1, o->y - 1, o->x + o->w + 1, o->y + o->h + 1, col, col, r, code, r, code, o->x + hw, o->y + hh, hw, hh, 9);
        } else if (e == exec_glass_refresh) backdrop_done = 0;
        else if (e == exec_text) gpu_text(a);
        else if (e == g3d_exec_zclear) { qflush(); gpu_clear_depth(); }
        /* other commands (custom ones from gfx_cmd_push) only exist on the CPU renderer */
        k++;
    }
    qflush();
    gpu_mark(GPU_2D);
}
