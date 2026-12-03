/* Tough 2D: software rendering into a 32-bit 0xRRGGBB framebuffer, bitmap font, BMP export. */
#include "tough.h"

u32 *gfx_fb;
int gfx_w, gfx_h;

void gfx_init(int w, int h) {
    gfx_w = w;
    gfx_h = h;
    gfx_fb = (u32 *)plat_alloc((usize)w * h * 4);
}

u32 rgb(i64 r, i64 g, i64 b) {
    return (u32)(clamp64(r, 0, 255) << 16 | clamp64(g, 0, 255) << 8 | clamp64(b, 0, 255));
}

u32 gfx_lerp_color(u32 a, u32 b, i64 t, i64 tmax) {
    i64 ar = a >> 16 & 255, ag = a >> 8 & 255, ab = a & 255;
    i64 br = b >> 16 & 255, bg = b >> 8 & 255, bb = b & 255;
    return rgb(ar + (br - ar) * t / tmax, ag + (bg - ag) * t / tmax, ab + (bb - ab) * t / tmax);
}

void gfx_clear(u32 color) { mem_fill32(gfx_fb, color, (usize)gfx_w * gfx_h); }

void gfx_pixel(int x, int y, u32 color) {
    if (x >= 0 && y >= 0 && x < gfx_w && y < gfx_h) gfx_fb[y * gfx_w + x] = color;
}

void gfx_hline(int x0, int x1, int y, u32 color) {
    if (y < 0 || y >= gfx_h) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= gfx_w) x1 = gfx_w - 1;
    if (x0 > x1) return;
    mem_fill32(gfx_fb + y * gfx_w + x0, color, (usize)(x1 - x0 + 1));
}

void gfx_rect(int x, int y, int w, int h, u32 color) {
    for (int yy = y; yy < y + h; yy++) gfx_hline(x, x + w - 1, yy, color);
}

void gfx_vgradient(int y0, int y1, u32 top, u32 bottom) {
    for (int y = y0; y < y1; y++) gfx_hline(0, gfx_w - 1, y, gfx_lerp_color(top, bottom, y - y0, y1 - y0));
}

void gfx_circle(int cx, int cy, int r, u32 color) {
    for (int dy = -r; dy <= r; dy++) {
        int hw = (int)isqrt((i64)r * r - (i64)dy * dy);
        gfx_hline(cx - hw, cx + hw, cy + dy, color);
    }
}

void gfx_shadow(int cx, int cy, int rx, int ry, int alpha) {
    if (rx <= 0 || ry <= 0) return;
    u32 keep = (u32)(256 - alpha);
    for (int dy = -ry; dy <= ry; dy++) {
        int y = cy + dy;
        if (y < 0 || y >= gfx_h) continue;
        int hw = (int)(rx * isqrt((i64)ry * ry - (i64)dy * dy) / ry);
        int x0 = (int)max64(cx - hw, 0), x1 = (int)min64(cx + hw, gfx_w - 1);
        for (u32 *p = gfx_fb + y * gfx_w + x0, *end = gfx_fb + y * gfx_w + x1; p <= end; p++) {
            u32 c = *p;
            *p = ((c & 0xFF00FF) * keep >> 8 & 0xFF00FF) | ((c & 0xFF00) * keep >> 8 & 0xFF00);
        }
    }
}

void gfx_ball(int cx, int cy, int r, u32 color) {
    if (r <= 0) return;
    i64 cr = color >> 16 & 255, cg = color >> 8 & 255, cb = color & 255;
    i64 r2 = (i64)r * r, lx = cx - r * 2 / 5, ly = cy - r * 2 / 5, ll = r2 * 3, spec = r2 / 14 + 1;
    int y1 = (int)min64(cy + r, gfx_h - 1);
    for (int y = (int)max64(cy - r, 0); y <= y1; y++) {
        i64 dy = y - cy, ey = y - ly;
        int hw = (int)isqrt(r2 - dy * dy);
        int x1 = (int)min64(cx + hw, gfx_w - 1);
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
            gfx_fb[y * gfx_w + x] = rgb(rr, gg, bb);
        }
    }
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
static const char font_sym[] = ":.-!/+";
static const u16 font_symg[6] = {G(0,2,0,2,0), G(0,0,0,0,2), G(0,0,7,0,0), G(2,2,2,0,2), G(1,1,2,4,4), G(0,2,7,2,0)};
#undef G

static u16 glyph(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (c >= 'A' && c <= 'Z') return font_az[c - 'A'];
    if (c >= '0' && c <= '9') return font_09[c - '0'];
    for (int i = 0; font_sym[i]; i++)
        if (font_sym[i] == c) return font_symg[i];
    return 0;
}

int gfx_text(int x, int y, const char *s, int scale, u32 color) {
    for (; *s; s++, x += 4 * scale) {
        u16 g = glyph(*s);
        for (int i = 0; i < 15; i++)
            if (g >> (14 - i) & 1) gfx_rect(x + i % 3 * scale, y + i / 3 * scale, scale, scale, color);
    }
    return x;
}

int gfx_text_shadow(int x, int y, const char *s, int scale, u32 color) {
    gfx_text(x + scale, y + scale, s, scale, 0x101018);
    return gfx_text(x, y, s, scale, color);
}

int gfx_text_width(const char *s, int scale) { return (int)str_len(s) * 4 * scale - scale; }

int gfx_save_bmp(const char *path) {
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
