/* Text from real fonts: TrueType outlines read from the font files the machine already has (on Windows,
 * C:\Windows\Fonts), nothing shipped and no library.
 *
 *   the file       glyf/loca outlines (quadratic), cmap (format 4 and 12), hmtx, a collection's (.ttc) first
 *                  font; a variable font's (fvar, avar, gvar) every weight and width, the outlines and the
 *                  advances (gvar's phantom points) moved to it; kerning from GPOS's 'kern' pairs (format 1
 *                  and 2, through extension lookups) or the old kern table
 *   the glyphs     each drawn once for its size: its outline cut into lines, the area each pixel has inside it
 *                  added up exactly (signed areas accumulated along each row), so edges are smooth at any
 *                  size; kept as white images, coloured when drawn (gfx_sprite_tint); an outline (the shape
 *                  grown) and a soft shadow are images of their own, made when first asked for
 *   the text       UTF-8, every letter the font has (Turkish's I and i, dotted and not, as they are); kerned,
 *                  optionally spaced out (track), placed at whole pixels.
 * A slant can be given to a style (an oblique): the outline is sheared before it is drawn. */

#include "tough.h"

#define TX_MAXPTS 4096
#define TX_CACHE 16384

struct Font {
    const u8 *b;
    usize size;
    u32 glyf, loca, hmtx, cmap, gvar, gpos, kern;
    int upem, nglyphs, loca_long, nhm, cmap_fmt;
    f32 ascent, descent, gap, cap;                  /* font units */
    int naxes;
    u32 axis_tag[8];
    f32 axis_min[8], axis_def[8], axis_max[8];
    u32 avar;
    f32 coord[8];                                   /* this style's place on each axis, normalised (-1..1) */
    f32 slant;                                      /* x += y * slant */
    f32 *adv;                                       /* advances (font units), worked out as asked for (-1: not yet) */
    struct Font *base;
};

static inline u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static inline i16 bes16(const u8 *p) { return (i16)be16(p); }
static inline u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static inline f32 f2dot14(const u8 *p) { return (f32)bes16(p) / 16384.0f; }

/* ---------------------------------------------------------------- the file */

static u32 tx_table(const u8 *b, usize size, u32 off, const char *tag) {
    if (off + 12 > size) return 0;
    int n = be16(b + off + 4);
    for (int i = 0; i < n; i++) {
        const u8 *r = b + off + 12 + 16 * i;
        if (off + 12 + 16 * i + 16 > size) return 0;
        if (r[0] == (u8)tag[0] && r[1] == (u8)tag[1] && r[2] == (u8)tag[2] && r[3] == (u8)tag[3]) {
            u32 o = be32(r + 8);
            return o < size ? o : 0;
        }
    }
    return 0;
}

Font *font_open(const char *path) {
    usize size = 0;
    const u8 *b = plat_read_file(path, &size);
    if (!b || size < 64) return 0;
    u32 off = 0;
    if (b[0] == 't' && b[1] == 't' && b[2] == 'c' && b[3] == 'f') off = be32(b + 12);   /* a collection: its first */
    u32 head = tx_table(b, size, off, "head"), maxp = tx_table(b, size, off, "maxp"), hhea = tx_table(b, size, off, "hhea");
    Font *f = plat_alloc(sizeof *f);
    f->b = b;
    f->size = size;
    f->glyf = tx_table(b, size, off, "glyf");
    f->loca = tx_table(b, size, off, "loca");
    f->hmtx = tx_table(b, size, off, "hmtx");
    f->cmap = 0;
    if (!head || !maxp || !hhea || !f->glyf || !f->loca || !f->hmtx) return 0;   /* CFF fonts are not read */
    f->upem = be16(b + head + 18);
    f->loca_long = bes16(b + head + 50);
    f->nglyphs = be16(b + maxp + 4);
    f->ascent = bes16(b + hhea + 4);
    f->descent = bes16(b + hhea + 6);
    f->gap = bes16(b + hhea + 8);
    f->nhm = be16(b + hhea + 34);
    u32 os2 = tx_table(b, size, off, "OS/2");
    f->cap = os2 && be16(b + os2) >= 2 ? bes16(b + os2 + 88) : f->ascent * 0.7f;
    u32 cmap = tx_table(b, size, off, "cmap");                                   /* Unicode: full (12), else BMP (4) */
    if (cmap) {
        int n = be16(b + cmap + 2), best = 0;
        for (int i = 0; i < n; i++) {
            const u8 *r = b + cmap + 4 + 8 * i;
            int pid = be16(r), eid = be16(r + 2);
            u32 sub = cmap + be32(r + 4);
            int fmt = be16(b + sub), score = fmt == 12 && (pid == 3 || pid == 0) ? 3 : fmt == 4 && (pid == 3 || pid == 0) ? 2 : 0;
            (void)eid;
            if (score > best) { best = score; f->cmap = sub; f->cmap_fmt = fmt; }
        }
    }
    f->gvar = tx_table(b, size, off, "gvar");
    f->gpos = tx_table(b, size, off, "GPOS");
    f->kern = tx_table(b, size, off, "kern");
    f->avar = tx_table(b, size, off, "avar");
    u32 fvar = tx_table(b, size, off, "fvar");
    if (fvar) {                                                                  /* the axes */
        u32 aoff = be16(b + fvar + 4), asz = be16(b + fvar + 10);
        f->naxes = be16(b + fvar + 8);
        if (f->naxes > 8) f->naxes = 8;
        for (int i = 0; i < f->naxes; i++) {
            const u8 *a = b + fvar + aoff + asz * i;
            f->axis_tag[i] = be32(a);
            f->axis_min[i] = (f32)(i32)be32(a + 4) / 65536.0f;
            f->axis_def[i] = (f32)(i32)be32(a + 8) / 65536.0f;
            f->axis_max[i] = (f32)(i32)be32(a + 12) / 65536.0f;
        }
    }
    f->adv = plat_alloc(sizeof(f32) * (usize)(f->nglyphs + 1));
    for (int i = 0; i <= f->nglyphs; i++) f->adv[i] = -1;
    f->base = f;
    return f;
}

/* a style of the same file: weight and width on a variable font's axes (0: as it is), a slant */
Font *font_style(Font *base, f32 weight, f32 width, f32 slant) {
    if (!base) return 0;
    Font *f = plat_alloc(sizeof *f);
    *f = *base->base;
    f->base = base->base;
    f->slant = slant;
    f->adv = plat_alloc(sizeof(f32) * (usize)(f->nglyphs + 1));
    for (int i = 0; i <= f->nglyphs; i++) f->adv[i] = -1;
    for (int i = 0; i < f->naxes; i++) {
        f32 v = f->axis_def[i];
        if (f->axis_tag[i] == 0x77676874u && weight > 0) v = weight;            /* 'wght' */
        if (f->axis_tag[i] == 0x77647468u && width > 0) v = width;              /* 'wdth' */
        v = v < f->axis_min[i] ? f->axis_min[i] : v > f->axis_max[i] ? f->axis_max[i] : v;
        f32 n = v < f->axis_def[i] ? (v - f->axis_def[i]) / (f->axis_def[i] - f->axis_min[i])
              : v > f->axis_def[i] ? (v - f->axis_def[i]) / (f->axis_max[i] - f->axis_def[i]) : 0;
        if (f->avar) {                                                           /* the axis's own curve */
            const u8 *p = f->b + f->avar + 8;
            for (int a = 0; a < i; a++) p += 2 + 4 * be16(p);
            int cnt = be16(p);
            for (int k = 0; k + 1 < cnt; k++) {
                f32 x0 = f2dot14(p + 2 + 4 * k), y0 = f2dot14(p + 4 + 4 * k), x1 = f2dot14(p + 6 + 4 * k), y1 = f2dot14(p + 8 + 4 * k);
                if (n >= x0 && n <= x1) { n = x1 > x0 ? y0 + (n - x0) * (y1 - y0) / (x1 - x0) : y0; break; }
            }
        }
        f->coord[i] = n;
    }
    return f;
}

int font_glyph(const Font *f, u32 cp) {
    if (!f || !f->cmap) return 0;
    const u8 *b = f->b, *t = b + f->cmap;
    if (f->cmap_fmt == 12) {
        u32 n = be32(t + 12), lo = 0, hi = n;
        while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            const u8 *g = t + 16 + 12 * mid;
            if (cp < be32(g)) hi = mid;
            else if (cp > be32(g + 4)) lo = mid + 1;
            else return (int)(be32(g + 8) + cp - be32(g));
        }
        return 0;
    }
    if (cp > 0xFFFF) return 0;
    int segs = be16(t + 6) / 2;
    const u8 *ends = t + 14, *starts = ends + 2 * segs + 2, *deltas = starts + 2 * segs, *ranges = deltas + 2 * segs;
    for (int i = 0; i < segs; i++) {
        if (cp > be16(ends + 2 * i)) continue;
        u32 st = be16(starts + 2 * i);
        if (cp < st) return 0;
        u32 ro = be16(ranges + 2 * i);
        if (!ro) return (int)((cp + be16(deltas + 2 * i)) & 0xFFFF);
        u32 g = be16(ranges + 2 * i + ro + 2 * (cp - st));
        return g ? (int)((g + be16(deltas + 2 * i)) & 0xFFFF) : 0;
    }
    return 0;
}

static u32 tx_glyph_at(const Font *f, int gid, u32 *len) {
    if (gid < 0 || gid >= f->nglyphs) { *len = 0; return 0; }
    const u8 *l = f->b + f->loca;
    u32 a = f->loca_long ? be32(l + 4 * gid) : 2u * be16(l + 2 * gid);
    u32 b = f->loca_long ? be32(l + 4 * gid + 4) : 2u * be16(l + 2 * gid + 2);
    *len = b > a ? b - a : 0;
    return f->glyf + a;
}

/* ---------------------------------------------------------------- a variable font's deltas (gvar) */

static f32 tx_scalar(const Font *f, const u8 *peak, const u8 *start, const u8 *end) {
    f32 s = 1;
    for (int a = 0; a < f->naxes; a++) {
        f32 p = f2dot14(peak + 2 * a), c = f->coord[a];
        if (p == 0) continue;
        f32 lo = start ? f2dot14(start + 2 * a) : (p < 0 ? p : 0), hi = end ? f2dot14(end + 2 * a) : (p > 0 ? p : 0);
        if (c < lo || c > hi || c == 0) return 0;
        if (c == p) continue;
        s *= c < p ? (c - lo) / (p - lo) : (hi - c) / (hi - p);
    }
    return s;
}

static const u8 *tx_points(const u8 *p, u16 *out, int *n, int total) {          /* packed point numbers */
    int cnt = *p++;
    if (cnt & 0x80) cnt = (cnt & 0x7F) << 8 | *p++;
    if (!cnt) { *n = -1; return p; }                                              /* all of them */
    int got = 0, v = 0;
    while (got < cnt) {
        int c = *p++, words = c & 0x80, run = (c & 0x7F) + 1;
        for (int k = 0; k < run && got < cnt; k++) {
            v += words ? be16(p) : *p;
            p += words ? 2 : 1;
            if (v < total && got < TX_MAXPTS) out[got] = (u16)v;
            got++;
        }
    }
    *n = cnt < TX_MAXPTS ? cnt : TX_MAXPTS;
    return p;
}

static const u8 *tx_deltas(const u8 *p, f32 *out, int n) {                       /* packed deltas */
    int got = 0;
    while (got < n) {
        int c = *p++, run = (c & 0x3F) + 1;
        for (int k = 0; k < run && got < n; k++, got++) {
            if (c & 0x80) out[got] = 0;
            else if (c & 0x40) { out[got] = bes16(p); p += 2; }
            else { out[got] = (f32)(i8)*p; p++; }
        }
    }
    return p;
}

/* the deltas untouched points take from the touched ones round them (IUP), for one contour [a, b] */
static void tx_iup(const f32 *ox, f32 *dx, const u8 *touch, int a, int b) {
    int first = -1;
    for (int i = a; i <= b; i++) if (touch[i]) { first = i; break; }
    if (first < 0) return;
    int prev = first;
    for (int k = 1; k <= b - a + 1; k++) {
        int i = a + (first - a + k) % (b - a + 1);
        if (!touch[i]) continue;
        for (int q = prev + 1;; q++) {                                           /* between prev and i */
            if (q > b) q = a;
            if (q == i) break;
            f32 x1 = ox[prev], x2 = ox[i], d1 = dx[prev], d2 = dx[i], x = ox[q];
            if (x1 > x2) { f32 t = x1; x1 = x2; x2 = t; t = d1; d1 = d2; d2 = t; }
            if (x <= x1) dx[q] = d1;
            else if (x >= x2) dx[q] = d2;
            else dx[q] = x1 == x2 ? (d1 == d2 ? d1 : 0) : d1 + (x - x1) * (d2 - d1) / (x2 - x1);
        }
        prev = i;
    }
}

/* add glyph gid's deltas at this style to n points (the outline's, then four phantoms); ends: the contours'
 * last points (simple glyphs: for IUP; 0 for a composite's components) */
static void tx_gvar(const Font *f, int gid, f32 *x, f32 *y, int n, const u16 *ends, int nends) {
    if (!f->gvar || !f->naxes) return;
    int any = 0;
    for (int a = 0; a < f->naxes; a++) any |= f->coord[a] != 0;
    if (!any) return;
    const u8 *g = f->b + f->gvar;
    int axes = be16(g + 4), nshared = be16(g + 6), flags = be16(g + 14);
    u32 shared = be32(g + 8), data = be32(g + 16);
    (void)nshared;
    if (axes != f->naxes || gid >= be16(g + 12)) return;
    u32 o0 = flags & 1 ? be32(g + 20 + 4 * gid) : 2u * be16(g + 20 + 2 * gid);
    u32 o1 = flags & 1 ? be32(g + 24 + 4 * gid) : 2u * be16(g + 22 + 2 * gid);
    if (o1 <= o0) return;
    const u8 *v = g + data + o0;
    int count = be16(v) & 0x0FFF, shared_pts = be16(v) & 0x8000;
    const u8 *ser = v + be16(v + 2), *h = v + 4;
    static u16 spts[TX_MAXPTS], ppts[TX_MAXPTS];
    static f32 ddx[TX_MAXPTS], ddy[TX_MAXPTS], ax[TX_MAXPTS], ay[TX_MAXPTS], ox[TX_MAXPTS], oy[TX_MAXPTS];
    static u8 touch[TX_MAXPTS];
    int nsp = 0;
    if (shared_pts) ser = tx_points(ser, spts, &nsp, n);
    if (n > TX_MAXPTS) return;
    for (int i = 0; i < n; i++) { ox[i] = x[i]; oy[i] = y[i]; }
    for (int t = 0; t < count; t++) {
        int size = be16(h), idx = be16(h + 2);
        const u8 *peak = idx & 0x8000 ? h + 4 : g + shared + 2 * axes * (idx & 0x0FFF);
        const u8 *hn = h + 4 + (idx & 0x8000 ? 2 * axes : 0), *st = 0, *en = 0;
        if (idx & 0x4000) { st = hn; en = hn + 2 * axes; hn += 4 * axes; }
        f32 s = tx_scalar(f, peak, st, en);
        const u8 *d = ser;
        ser += size;
        h = hn;
        if (s == 0) continue;
        const u16 *pts = spts;
        int np = nsp;
        if (idx & 0x2000) { d = tx_points(d, ppts, &np, n); pts = ppts; }
        int cnt = np < 0 ? n : np;
        d = tx_deltas(d, ddx, cnt);
        tx_deltas(d, ddy, cnt);
        if (np < 0) {
            for (int i = 0; i < n; i++) { x[i] += ddx[i] * s; y[i] += ddy[i] * s; }
            continue;
        }
        for (int i = 0; i < n; i++) { ax[i] = 0; ay[i] = 0; touch[i] = 0; }
        for (int k = 0; k < cnt; k++) { int p = pts[k]; if (p < n) { ax[p] = ddx[k]; ay[p] = ddy[k]; touch[p] = 1; } }
        if (ends)                                                                /* the outline's untouched points */
            for (int c = 0, a = 0; c < nends; a = ends[c] + 1, c++) {
                tx_iup(ox, ax, touch, a, ends[c]);
                tx_iup(oy, ay, touch, a, ends[c]);
            }
        for (int i = 0; i < n; i++) { x[i] += ax[i] * s; y[i] += ay[i] * s; }
    }
}

/* ---------------------------------------------------------------- outlines */

typedef struct { f32 x, y; u8 on; } TxPt;

/* glyph gid's outline at this style: points (font units, y up), the last point of each contour; its
 * advance in *adv */
static int tx_outline(const Font *f, int gid, TxPt *pts, int max, u16 *ends, int *ncont, int maxc, f32 *adv, int depth) {
    u32 len, at = tx_glyph_at(f, gid, &len);
    const u8 *b = f->b;
    const u8 *hm = b + f->hmtx;
    f32 aw = gid < f->nhm ? be16(hm + 4 * gid) : be16(hm + 4 * (f->nhm - 1));
    f32 lsb = gid < f->nhm ? bes16(hm + 4 * gid + 2) : bes16(hm + 4 * f->nhm + 2 * (gid - f->nhm));
    *ncont = 0;
    static f32 px[TX_MAXPTS + 4], py[TX_MAXPTS + 4];
    if (!len) {                                                                 /* a space: only its advance moves */
        f32 xs[4] = {0, aw, 0, 0}, ys[4] = {0, 0, 0, 0};
        tx_gvar(f, gid, xs, ys, 4, 0, 0);
        *adv = xs[1] - xs[0];
        return 0;
    }
    const u8 *g = b + at;
    int nc = bes16(g);
    f32 xmin = bes16(g + 2);
    if (nc >= 0) {
        if (nc > maxc) return 0;
        const u8 *p = g + 10;
        for (int c = 0; c < nc; c++) ends[c] = be16(p + 2 * c);
        int n = nc ? ends[nc - 1] + 1 : 0;
        if (n > max || n > TX_MAXPTS) return 0;
        p += 2 * nc;
        p += 2 + be16(p);                                                       /* past the instructions */
        static u8 fl[TX_MAXPTS];
        for (int i = 0; i < n;) {
            u8 c = *p++;
            fl[i++] = c;
            if (c & 8) for (int r = *p++; r > 0 && i < n; r--) fl[i++] = c;
        }
        f32 v = 0;
        for (int i = 0; i < n; i++) {
            u8 c = fl[i];
            if (c & 2) { v += c & 16 ? *p : -(f32)*p; p++; }
            else if (!(c & 16)) { v += bes16(p); p += 2; }
            px[i] = v;
        }
        v = 0;
        for (int i = 0; i < n; i++) {
            u8 c = fl[i];
            if (c & 4) { v += c & 32 ? *p : -(f32)*p; p++; }
            else if (!(c & 32)) { v += bes16(p); p += 2; }
            py[i] = v;
        }
        f32 o = xmin - lsb;                                                      /* the phantom points */
        px[n] = o; py[n] = 0; px[n + 1] = o + aw; py[n + 1] = 0; px[n + 2] = 0; py[n + 2] = 0; px[n + 3] = 0; py[n + 3] = 0;
        tx_gvar(f, gid, px, py, n + 4, ends, nc);
        for (int i = 0; i < n; i++) { pts[i].x = px[i] - px[n]; pts[i].y = py[i]; pts[i].on = fl[i] & 1; }
        *adv = px[n + 1] - px[n];
        *ncont = nc;
        return n;
    }
    /* a composite: its parts, each moved (and maybe scaled) into place */
    if (depth > 6) return 0;
    const u8 *p = g + 10;
    int ncomp = 0;
    struct { int gid; f32 dx, dy, a, bb, c, d; } comp[32];
    for (;;) {
        int fl = be16(p), cg = be16(p + 2);
        p += 4;
        f32 dx, dy;
        if (fl & 1) { dx = bes16(p); dy = bes16(p + 2); p += 4; } else { dx = (f32)(i8)p[0]; dy = (f32)(i8)p[1]; p += 2; }
        f32 a = 1, bb = 0, c = 0, d = 1;
        if (fl & 8) { a = d = f2dot14(p); p += 2; }
        else if (fl & 0x40) { a = f2dot14(p); d = f2dot14(p + 2); p += 4; }
        else if (fl & 0x80) { a = f2dot14(p); bb = f2dot14(p + 2); c = f2dot14(p + 4); d = f2dot14(p + 6); p += 8; }
        if (!(fl & 2)) dx = dy = 0;                                              /* matched points: not read */
        if (ncomp < 32) { comp[ncomp].gid = cg; comp[ncomp].dx = dx; comp[ncomp].dy = dy; comp[ncomp].a = a; comp[ncomp].bb = bb; comp[ncomp].c = c; comp[ncomp].d = d; ncomp++; }
        if (!(fl & 0x20)) break;
    }
    f32 cx[36], cy[36], o = xmin - lsb;
    for (int i = 0; i < ncomp; i++) { cx[i] = comp[i].dx; cy[i] = comp[i].dy; }
    cx[ncomp] = o; cy[ncomp] = 0; cx[ncomp + 1] = o + aw; cy[ncomp + 1] = 0; cx[ncomp + 2] = cx[ncomp + 3] = cy[ncomp + 2] = cy[ncomp + 3] = 0;
    tx_gvar(f, gid, cx, cy, ncomp + 4, 0, 0);
    int n = 0;
    for (int i = 0; i < ncomp; i++) {
        int sc;
        f32 sub_adv;
        int m = tx_outline(f, comp[i].gid, pts + n, max - n, ends + *ncont, &sc, maxc - *ncont, &sub_adv, depth + 1);
        for (int k = 0; k < m; k++) {
            TxPt *q = &pts[n + k];
            f32 X = q->x, Y = q->y;
            q->x = X * comp[i].a + Y * comp[i].c + cx[i];
            q->y = X * comp[i].bb + Y * comp[i].d + cy[i];
        }
        for (int c = 0; c < sc; c++) ends[*ncont + c] += (u16)n;
        *ncont += sc;
        n += m;
    }
    for (int k = 0; k < n; k++) pts[k].x -= cx[ncomp];
    *adv = cx[ncomp + 1] - cx[ncomp];
    return n;
}

static f32 tx_advance(Font *f, int gid) {
    if (gid < 0 || gid >= f->nglyphs) return 0;
    if (f->adv[gid] >= 0) return f->adv[gid];
    static TxPt pts[TX_MAXPTS];
    static u16 ends[512];
    int nc;
    f32 a = 0;
    tx_outline(f, gid, pts, TX_MAXPTS, ends, &nc, 512, &a, 0);
    f->adv[gid] = a > 0 ? a : 0;
    return f->adv[gid];
}

/* ---------------------------------------------------------------- kerning */

static int tx_coverage(const u8 *c, int gid) {
    int fmt = be16(c), n = be16(c + 2);
    if (fmt == 1) {
        int lo = 0, hi = n;
        while (lo < hi) {
            int mid = (lo + hi) / 2, g = be16(c + 4 + 2 * mid);
            if (g == gid) return mid;
            if (g < gid) lo = mid + 1; else hi = mid;
        }
        return -1;
    }
    for (int i = 0; i < n; i++) {
        const u8 *r = c + 4 + 6 * i;
        if (gid >= be16(r) && gid <= be16(r + 2)) return be16(r + 4) + gid - be16(r);
    }
    return -1;
}

static int tx_class(const u8 *c, int gid) {
    int fmt = be16(c);
    if (fmt == 1) {
        int st = be16(c + 2), n = be16(c + 4);
        return gid >= st && gid < st + n ? be16(c + 6 + 2 * (gid - st)) : 0;
    }
    int n = be16(c + 2);
    for (int i = 0; i < n; i++) {
        const u8 *r = c + 4 + 6 * i;
        if (gid >= be16(r) && gid <= be16(r + 2)) return be16(r + 4);
    }
    return 0;
}

static int tx_vsize(int fmt) { int n = 0; for (int b = 0; b < 8; b++) n += fmt >> b & 1; return 2 * n; }

static f32 tx_xadv(const u8 *v, int fmt) {                                      /* a ValueRecord's XAdvance */
    if (!(fmt & 4)) return 0;
    int skip = (fmt & 1) + (fmt >> 1 & 1);
    return bes16(v + 2 * skip);
}

static f32 tx_pairpos(const u8 *s, int l, int r) {
    int fmt = be16(s), f1 = be16(s + 4), f2 = be16(s + 6);
    int ci = tx_coverage(s + be16(s + 2), l);
    if (ci < 0) return 0;
    int v1 = tx_vsize(f1), v2 = tx_vsize(f2);
    if (fmt == 1) {
        if (ci >= be16(s + 8)) return 0;
        const u8 *set = s + be16(s + 10 + 2 * ci);
        int n = be16(set), lo = 0, hi = n, rec = 2 + v1 + v2;
        while (lo < hi) {
            int mid = (lo + hi) / 2, g = be16(set + 2 + rec * mid);
            if (g == r) return tx_xadv(set + 2 + rec * mid + 2, f1);
            if (g < r) lo = mid + 1; else hi = mid;
        }
        return 0;
    }
    if (fmt == 2) {
        int c1 = tx_class(s + be16(s + 8), l), c2 = tx_class(s + be16(s + 10), r), n1 = be16(s + 12), n2 = be16(s + 14);
        if (c1 >= n1 || c2 >= n2) return 0;
        return tx_xadv(s + 16 + (c1 * n2 + c2) * (v1 + v2), f1);
    }
    return 0;
}

static f32 tx_kern_units(const Font *f, int l, int r) {
    const u8 *b = f->b;
    if (f->gpos) {
        const u8 *g = b + f->gpos, *fl = g + be16(g + 6), *ll = g + be16(g + 8);
        int nf = be16(fl);
        for (int i = 0; i < nf; i++) {
            const u8 *rec = fl + 2 + 6 * i;
            if (!(rec[0] == 'k' && rec[1] == 'e' && rec[2] == 'r' && rec[3] == 'n')) continue;
            const u8 *feat = fl + be16(rec + 4);
            int nl = be16(feat + 2);
            for (int k = 0; k < nl; k++) {
                const u8 *lk = ll + be16(ll + 2 + 2 * be16(feat + 4 + 2 * k));
                int type = be16(lk), ns = be16(lk + 4);
                for (int s = 0; s < ns; s++) {
                    const u8 *sub = lk + be16(lk + 6 + 2 * s);
                    int t = type;
                    if (t == 9) { t = be16(sub + 2); sub += be32(sub + 4); }
                    if (t != 2) continue;
                    f32 v = tx_pairpos(sub, l, r);
                    if (v != 0) return v;
                }
            }
            return 0;                                                            /* the first 'kern' feature: one script's */
        }
        return 0;
    }
    if (f->kern && be16(b + f->kern) == 0 && be16(b + f->kern + 2) > 0) {        /* the old table, format 0 */
        const u8 *t = b + f->kern + 4;
        if (be16(t + 4) >> 8 != 0) return 0;
        int n = be16(t + 6), lo = 0, hi = n;
        u32 key = (u32)l << 16 | (u32)r;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            u32 k = be32(t + 14 + 6 * mid);
            if (k == key) return bes16(t + 14 + 6 * mid + 4);
            if (k < key) lo = mid + 1; else hi = mid;
        }
    }
    return 0;
}

/* pairs asked for before, remembered */
#define TX_KCACHE 4096
static struct { const Font *f; i32 l, r; f32 v; } tx_kc[TX_KCACHE];

static f32 tx_kern(const Font *f, int l, int r) {
    if (!l || !r) return 0;
    u32 h = ((u32)l * 2654435761u ^ (u32)r * 40503u ^ (u32)(usize)f) & (TX_KCACHE - 1);
    if (tx_kc[h].f == f && tx_kc[h].l == l && tx_kc[h].r == r) return tx_kc[h].v;
    f32 v = tx_kern_units(f, l, r);
    tx_kc[h].f = f; tx_kc[h].l = l; tx_kc[h].r = r; tx_kc[h].v = v;
    return v;
}

/* ---------------------------------------------------------------- drawing a glyph's coverage */

/* one line of the outline into the area accumulator: each pixel it crosses gets the signed area left of it */
static void tx_line(f32 *acc, int w, int h, f32 x0, f32 y0, f32 x1, f32 y1) {
    if (y0 == y1) return;
    f32 dir = 1;
    if (y0 > y1) { f32 t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
    f32 dxdy = (x1 - x0) / (y1 - y0), x = x0;
    if (y0 < 0) x -= y0 * dxdy;
    int ys = y0 < 0 ? 0 : (int)y0, ye = y1 > h ? h : (int)(y1 + 0.999999f);
    for (int y = ys; y < ye; y++) {
        f32 *row = acc + (usize)y * w;
        f32 dy = ((f32)(y + 1) < y1 ? (f32)(y + 1) : y1) - ((f32)y > y0 ? (f32)y : y0);
        f32 xn = x + dxdy * dy, d = dy * dir;
        f32 a0 = x < xn ? x : xn, a1 = x < xn ? xn : x;
        if (a0 < 0) a0 = 0;                                                     /* the pad keeps them in; to be safe */
        if (a1 > w - 1.001f) a1 = w - 1.001f;
        if (a0 > a1) a0 = a1;
        f32 fl0 = (f32)(int)a0;
        int i0 = (int)a0, i1 = (int)(a1 + 0.999999f);
        if (i1 <= i0 + 1) {
            f32 xm = 0.5f * (x + xn) - fl0;
            row[i0] += d - d * xm;
            if (i0 + 1 < w) row[i0 + 1] += d * xm;
        } else {
            f32 s = 1 / (a1 - a0), f0 = a0 - fl0, c0 = 0.5f * s * (1 - f0) * (1 - f0);
            f32 f1 = a1 - (f32)i1 + 1, cm = 0.5f * s * f1 * f1;
            row[i0] += d * c0;
            if (i1 == i0 + 2) row[i0 + 1] += d * (1 - c0 - cm);
            else {
                f32 c1 = s * (1.5f - f0);
                row[i0 + 1] += d * (c1 - c0);
                for (int i = i0 + 2; i < i1 - 1; i++) row[i] += d * s;
                f32 c2 = c1 + (f32)(i1 - i0 - 3) * s;
                row[i1 - 1] += d * (1 - c2 - cm);
            }
            if (i1 < w) row[i1] += d * cm;
        }
        x = xn;
    }
}

static void tx_quad(f32 *acc, int w, int h, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1) {
    f32 ex = x0 - 2 * cx + x1, ey = y0 - 2 * cy + y1;
    int segs = 1 + (int)tough_sqrtf(tough_sqrtf(ex * ex + ey * ey) * 6);
    if (segs > 32) segs = 32;
    f32 px = x0, py = y0;
    for (int q = 1; q <= segs; q++) {
        f32 t = (f32)q / segs, u = 1 - t;
        f32 nx = u * u * x0 + 2 * u * t * cx + t * t * x1, ny = u * u * y0 + 2 * u * t * cy + t * t * y1;
        tx_line(acc, w, h, px, py, nx, ny);
        px = nx; py = ny;
    }
}

typedef struct { const Font *f; i32 key, gid; u8 kind; Image *img; i16 dx, dy; } TxGlyph;   /* kind: 0 plain, 1 outline, 2 shadow */
static TxGlyph *tx_cache;
static int tx_used;

/* glyph gid of style f at px pixels to the em, as a white image; dx, dy: where its top left goes from the pen
 * (on the baseline) */
static TxGlyph *tx_get(Font *f, int gid, f32 px, int kind, f32 r) {
    if (!tx_cache) tx_cache = plat_alloc(sizeof(TxGlyph) * TX_CACHE);
    i32 key = (i32)(px * 4 + 0.5f) * 8 + kind;
    u32 h = ((u32)gid * 2654435761u ^ (u32)key * 40503u ^ (u32)((usize)f >> 4) * 97u) & (TX_CACHE - 1);
    for (int probe = 0; probe < 32; probe++, h = (h + 1) & (TX_CACHE - 1)) {
        TxGlyph *g = &tx_cache[h];
        if (g->f == f && g->key == key && g->gid == gid) return g;
        if (!g->f) break;
    }
    TxGlyph *g = &tx_cache[h];
    if (g->f) return 0;                                                          /* full here: not drawn */
    tx_used++;
    g->f = f; g->key = key; g->gid = gid; g->kind = (u8)kind; g->img = 0; g->dx = g->dy = 0;
    static TxPt pts[TX_MAXPTS];
    static u16 ends[512];
    int nc;
    f32 adv;
    int n = tx_outline(f, gid, pts, TX_MAXPTS, ends, &nc, 512, &adv, 0);
    if (n <= 0) return g;
    f32 s = px / (f32)f->upem;
    f32 x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int i = 0; i < n; i++) {                                                /* to pixels: y down, the slant */
        f32 X = (pts[i].x + pts[i].y * f->slant) * s, Y = -pts[i].y * s;
        pts[i].x = X; pts[i].y = Y;
        x0 = X < x0 ? X : x0; x1 = X > x1 ? X : x1; y0 = Y < y0 ? Y : y0; y1 = Y > y1 ? Y : y1;
    }
    int pad = kind ? (int)(r + 2.5f) : 1;
    int ix = (int)(x0 < 0 ? x0 - 1 : x0) - pad, iy = (int)(y0 < 0 ? y0 - 1 : y0) - pad;
    int w = (int)(x1 + 1) - ix + pad + 1, hh = (int)(y1 + 1) - iy + pad + 1;
    if (w <= 0 || hh <= 0 || w > 2048 || hh > 2048) return g;
    f32 *acc = plat_alloc(sizeof(f32) * ((usize)w * hh + 2));
    for (int c = 0, a = 0; c < nc; a = ends[c] + 1, c++) {                       /* each contour, its curves flattened */
        int b = ends[c], cnt = b - a + 1;
        if (cnt < 2) continue;
        int st = -1;
        for (int i = a; i <= b; i++) if (pts[i].on) { st = i; break; }
        f32 sx, sy;
        int k0, nk;
        if (st >= 0) { sx = pts[st].x - ix; sy = pts[st].y - iy; k0 = st + 1; nk = cnt - 1; }
        else { sx = (pts[a].x + pts[b].x) / 2 - ix; sy = (pts[a].y + pts[b].y) / 2 - iy; k0 = a; nk = cnt; }   /* all off */
        f32 cx = sx, cy = sy, qx = 0, qy = 0;
        int have_q = 0;
        for (int k = 0; k < nk; k++) {
            const TxPt *p = &pts[a + (k0 - a + k) % cnt];
            f32 tx = p->x - ix, ty = p->y - iy;
            if (p->on) {
                if (have_q) tx_quad(acc, w, hh, cx, cy, qx, qy, tx, ty);
                else tx_line(acc, w, hh, cx, cy, tx, ty);
                cx = tx; cy = ty; have_q = 0;
            } else {
                if (have_q) {                                                    /* two off points: an on one between */
                    f32 mx = (qx + tx) / 2, my = (qy + ty) / 2;
                    tx_quad(acc, w, hh, cx, cy, qx, qy, mx, my);
                    cx = mx; cy = my;
                }
                qx = tx; qy = ty; have_q = 1;
            }
        }
        if (have_q) tx_quad(acc, w, hh, cx, cy, qx, qy, sx, sy);                 /* closed */
        else tx_line(acc, w, hh, cx, cy, sx, sy);
    }
    Image *img = image_new(w, hh);
    f32 sum = 0;
    static f32 cov[2048 * 2048 / 16];
    f32 *cv = (usize)w * hh <= sizeof cov / sizeof cov[0] ? cov : plat_alloc(sizeof(f32) * (usize)w * hh);
    for (int y = 0; y < hh; y++)
        for (int x = 0; x < w; x++) {
            sum += acc[(usize)y * w + x];
            f32 a = sum < 0 ? -sum : sum;
            cv[y * w + x] = a > 1 ? 1 : a;
        }
    if (kind == 1) {                                                             /* the outline: the shape grown by r */
        static const f32 dirs[16][2] = {{1, 0}, {0.924f, 0.383f}, {0.707f, 0.707f}, {0.383f, 0.924f}, {0, 1}, {-0.383f, 0.924f},
                                        {-0.707f, 0.707f}, {-0.924f, 0.383f}, {-1, 0}, {-0.924f, -0.383f}, {-0.707f, -0.707f},
                                        {-0.383f, -0.924f}, {0, -1}, {0.383f, -0.924f}, {0.707f, -0.707f}, {0.924f, -0.383f}};
        f32 *grown = plat_alloc(sizeof(f32) * (usize)w * hh);
        for (int y = 0; y < hh; y++)
            for (int x = 0; x < w; x++) {
                f32 m = cv[y * w + x];
                for (f32 rr = r * 0.5f; rr <= r + 0.01f; rr += r * 0.5f)
                    for (int k = 0; k < 16; k++) {
                        f32 sx2 = x + dirs[k][0] * rr, sy2 = y + dirs[k][1] * rr;
                        int qx2 = (int)(sx2 + 0.5f), qy2 = (int)(sy2 + 0.5f);
                        if (qx2 < 0 || qy2 < 0 || qx2 >= w || qy2 >= hh) continue;
                        f32 v = cv[qy2 * w + qx2];
                        m = v > m ? v : m;
                    }
                grown[y * w + x] = m;
            }
        for (int i = 0; i < w * hh; i++) cv[i] = grown[i];
        plat_free(grown, sizeof(f32) * (usize)w * hh);
    } else if (kind == 2) {                                                      /* the shadow: softened */
        f32 *tmp = plat_alloc(sizeof(f32) * (usize)w * hh);
        int R = (int)(r + 0.5f);
        if (R < 1) R = 1;
        for (int pass = 0; pass < 2; pass++)
            for (int y = 0; y < hh; y++)
                for (int x = 0; x < w; x++) {
                    f32 t = 0;
                    int c = 0;
                    for (int k = -R; k <= R; k++) {
                        int qx2 = pass ? x : x + k, qy2 = pass ? y + k : y;
                        if (qx2 < 0 || qy2 < 0 || qx2 >= w || qy2 >= hh) { c++; continue; }
                        t += (pass ? tmp : cv)[qy2 * w + qx2];
                        c++;
                    }
                    (pass ? cv : tmp)[y * w + x] = t / c;
                }
        plat_free(tmp, sizeof(f32) * (usize)w * hh);
    }
    for (int i = 0; i < w * hh; i++) {
        u32 a = (u32)(cv[i] * 255 + 0.5f);
        img->px[i] = a << 24 | 0xFFFFFF;
    }
    if (cv != cov) plat_free(cv, sizeof(f32) * (usize)w * hh);
    plat_free(acc, sizeof(f32) * ((usize)w * hh + 2));
    g->img = img;
    g->dx = (i16)ix;
    g->dy = (i16)iy;
    return g;
}

/* ---------------------------------------------------------------- text */

static u32 tx_utf8(const char **s) {
    const u8 *p = (const u8 *)*s;
    u32 c = *p++;
    if (c >= 0xC0) {
        int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        c &= 0x3F >> n;
        for (int k = 0; k < n && (*p & 0xC0) == 0x80; k++) c = c << 6 | (*p++ & 0x3F);
    }
    *s = (const char *)p;
    return c;
}

f32 font_cap(const Font *f, f32 px) { return f ? f->cap * px / f->upem : 0; }
f32 font_ascent(const Font *f, f32 px) { return f ? f->ascent * px / f->upem : 0; }
f32 font_descent(const Font *f, f32 px) { return f ? -f->descent * px / f->upem : 0; }

f32 text_widthf(Font *f, f32 px, const char *s, f32 track) {
    if (!f) return 0;
    f32 sc = px / f->upem, x = 0;
    int prev = 0, n = 0;
    while (*s) {
        int g = font_glyph(f, tx_utf8(&s));
        x += (tx_advance(f, g) + tx_kern(f, prev, g)) * sc;
        prev = g;
        n++;
    }
    return n ? x + track * (n - 1) : 0;
}

int text_width(Font *f, f32 px, const char *s, f32 track) { return (int)(text_widthf(f, px, s, track) + 0.5f); }

/* draw s with its capitals' tops at y; fx: TEXT_SHADOW, TEXT_OUTLINE (in fx_color; its alpha too) */
int text_draw(Font *f, f32 px, int x, int y, const char *s, u32 color, int fx, u32 fx_color, f32 track) {
    if (!f) return x;
    f32 sc = px / f->upem, base = y + f->cap * sc, pen = (f32)x;
    f32 r = fx & TEXT_OUTLINE ? (px / 14 > 1.2f ? px / 14 : 1.2f) : px / 18 > 1 ? px / 18 : 1;
    int prev = 0;
    for (int pass = (fx & (TEXT_SHADOW | TEXT_OUTLINE)) ? 0 : 1; pass < 2; pass++) {
        const char *t = s;
        pen = (f32)x;
        prev = 0;
        while (*t) {
            int g = font_glyph(f, tx_utf8(&t));
            pen += tx_kern(f, prev, g) * sc;
            TxGlyph *G = tx_get(f, g, px, pass ? 0 : fx & TEXT_OUTLINE ? 1 : 2, r);
            if (G && G->img) {
                int gx = (int)(pen + 0.5f) + G->dx, gy = (int)(base + 0.5f) + G->dy;
                if (pass) gfx_sprite_tint(G->img, gx, gy, color);
                else {
                    f32 off = fx & TEXT_OUTLINE ? 0 : px / 22 > 1 ? px / 22 : 1;
                    gfx_sprite_tint(G->img, gx + (int)(off + 0.5f), gy + (int)(off + 0.5f), fx_color);
                }
            }
            pen += tx_advance(f, g) * sc + track;
            prev = g;
        }
    }
    return (int)(pen + 0.5f);
}

/* the string as an image of its own (white, its alpha the letters), for drawing into other pictures;
 * *base: the baseline's row in it. 0 if there is nothing to show. Not a sprite: image_free it. */
Image *text_image(Font *f, f32 px, const char *s, f32 track, int *base) {
    if (!f || !*s) return 0;
    f32 sc = px / f->upem, asc = f->ascent * sc, desc = -f->descent * sc;
    int pad = 2, w = (int)(text_widthf(f, px, s, track) + px * 0.2f) + 2 * pad, h = (int)(asc + desc) + 2 * pad;
    if (w <= 2 * pad || h <= 0) return 0;
    Image *img = image_new(w, h);
    int b = pad + (int)(asc + 0.5f);
    f32 pen = (f32)pad;
    int prev = 0;
    while (*s) {
        int g = font_glyph(f, tx_utf8(&s));
        pen += tx_kern(f, prev, g) * sc;
        TxGlyph *G = tx_get(f, g, px, 0, 0);
        if (G && G->img) {
            int gx = (int)(pen + 0.5f) + G->dx, gy = b + G->dy;
            for (int y = 0; y < G->img->h; y++)
                for (int x = 0; x < G->img->w; x++) {
                    int X = gx + x, Y = gy + y;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    u32 a = G->img->px[y * G->img->w + x] >> 24, o = img->px[Y * w + X] >> 24;
                    if (a > o) img->px[Y * w + X] = a << 24 | 0xFFFFFF;
                }
        }
        pen += tx_advance(f, g) * sc + track;
        prev = g;
    }
    *base = b;
    return img;
}
