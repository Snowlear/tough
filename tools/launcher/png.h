/* PNG files, read into an Image: a game's icon. Every colour type and depth but 16 bits a channel and
 * interlaced files, up to 2048 x 2048; a file it can't read, or a damaged one, gives 0. */

typedef struct { const u8 *in; usize n, at; u32 acc; int bits, bad; u8 *out; usize cap, len; } Inflate;
typedef struct { u16 count[16], sym[288]; } Huff;

static u32 inf_bits(Inflate *z, int k) {
    while (z->bits < k) {
        if (z->at >= z->n) { z->bad = 1; return 0; }
        z->acc |= (u32)z->in[z->at++] << z->bits;
        z->bits += 8;
    }
    u32 v = z->acc & ((1u << k) - 1);
    z->acc >>= k;
    z->bits -= k;
    return v;
}

static void huff_make(Huff *h, const u8 *lens, int n) {
    int at[16];
    mem_set(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) h->count[lens[i]]++;
    h->count[0] = 0;
    at[1] = 0;
    for (int i = 1; i < 15; i++) at[i + 1] = at[i] + h->count[i];
    for (int i = 0; i < n; i++) if (lens[i]) h->sym[at[lens[i]]++] = (u16)i;
}

static int huff_sym(Inflate *z, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16 && !z->bad; len++) {
        code |= (int)inf_bits(z, 1);
        int c = h->count[len];
        if (code - c < first) return h->sym[index + code - first];
        index += c;
        first = (first + c) << 1;
        code <<= 1;
    }
    z->bad = 1;
    return 0;
}

/* a zlib stream into out: 1 if it gave exactly cap bytes */
static int inflate(Inflate *z) {
    static const u16 len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const u8 len_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const u16 dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const u8 order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    static Huff lit, dist;
    u8 lens[320];
    inf_bits(z, 16);                                 /* zlib's header */
    for (int last = 0; !last && !z->bad;) {
        last = (int)inf_bits(z, 1);
        int type = (int)inf_bits(z, 2);
        if (type == 0) {                             /* stored */
            z->acc = 0;
            z->bits = 0;
            u32 n = inf_bits(z, 16), check = inf_bits(z, 16);
            if (z->bad || (n ^ check) != 0xFFFF || n > z->n - z->at || n > z->cap - z->len) return 0;
            mem_copy(z->out + z->len, z->in + z->at, n);
            z->at += n;
            z->len += n;
            continue;
        }
        if (type == 3) return 0;
        int nl = 288, nd = 30;
        if (type == 1) {
            for (int i = 0; i < 288; i++) lens[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            for (int i = 0; i < 30; i++) lens[288 + i] = 5;
        } else {
            nl = (int)inf_bits(z, 5) + 257;
            nd = (int)inf_bits(z, 5) + 1;
            int nc = (int)inf_bits(z, 4) + 4;
            if (nl > 286 || nd > 30) return 0;
            mem_set(lens, 0, sizeof lens);
            for (int i = 0; i < nc; i++) lens[order[i]] = (u8)inf_bits(z, 3);
            huff_make(&lit, lens, 19);
            for (int i = 0; i < nl + nd && !z->bad;) {
                int s = huff_sym(z, &lit), v = 0, k = 1;
                if (s < 16) v = s;
                else if (s == 16) { if (!i) return 0; v = lens[i - 1]; k = 3 + (int)inf_bits(z, 2); }
                else k = s == 17 ? 3 + (int)inf_bits(z, 3) : 11 + (int)inf_bits(z, 7);
                if (i + k > nl + nd) return 0;
                while (k--) lens[i++] = (u8)v;
            }
        }
        huff_make(&lit, lens, nl);
        huff_make(&dist, lens + nl, nd);
        while (!z->bad) {
            int s = huff_sym(z, &lit);
            if (z->bad || s == 256) break;
            if (s < 256) {
                if (z->len >= z->cap) return 0;
                z->out[z->len++] = (u8)s;
                continue;
            }
            if (s > 285) return 0;
            usize n = len_base[s - 257] + inf_bits(z, len_more[s - 257]);
            int d = huff_sym(z, &dist);
            if (d > 29) return 0;
            usize back = dist_base[d] + inf_bits(z, d < 4 ? 0 : d / 2 - 1);
            if (z->bad || back > z->len || n > z->cap - z->len) return 0;
            for (; n; n--, z->len++) z->out[z->len] = z->out[z->len - back];
        }
    }
    return !z->bad && z->len == z->cap;
}

static u32 be32(const u8 *b) { return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3]; }

static Image *png_read(const u8 *b, usize size) {
    static const u8 sign[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    static u32 pal[256];
    if (size < 45 || be32(b + 12) != 0x49484452) return 0;
    for (int i = 0; i < 8; i++) if (b[i] != sign[i]) return 0;
    u32 w = be32(b + 16), h = be32(b + 20);
    int depth = b[24], type = b[25], ch = type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 1;
    if (!w || !h || w > 2048 || h > 2048 || b[28]) return 0;
    if (type != 0 && type != 2 && type != 3 && type != 4 && type != 6) return 0;
    if (depth != 8 && !(ch == 1 && (depth == 1 || depth == 2 || depth == 4))) return 0;

    i32 key[3] = {-1, -1, -1};                       /* tRNS of a picture without alpha: the see-through colour */
    usize nz = 0;
    u8 *zs = plat_alloc(size);                       /* the IDATs, one after the other */
    for (int i = 0; i < 256; i++) pal[i] = 0xFF000000u;
    for (usize at = 8; at + 12 <= size;) {
        u32 n = be32(b + at), id = be32(b + at + 4);
        const u8 *d = b + at + 8;
        if (n > size - at - 12) break;
        if (id == 0x49444154) { mem_copy(zs + nz, d, n); nz += n; }
        if (id == 0x504C5445) for (u32 i = 0; i < n / 3 && i < 256; i++) pal[i] = 0xFF000000u | (u32)d[i * 3] << 16 | (u32)d[i * 3 + 1] << 8 | d[i * 3 + 2];
        if (id == 0x74524E53 && type == 3) for (u32 i = 0; i < n && i < 256; i++) pal[i] = (pal[i] & 0xFFFFFF) | (u32)d[i] << 24;
        if (id == 0x74524E53 && (type == 0 || type == 2)) for (int i = 0; i < ch && (u32)i * 2 + 1 < n; i++) key[i] = d[i * 2 + 1];
        if (id == 0x49454E44) break;
        at += (usize)n + 12;
    }

    usize row = ((usize)w * (usize)(ch * depth) + 7) / 8, raw = (row + 1) * h;
    int bpp = ch * depth / 8 > 0 ? ch * depth / 8 : 1;
    Inflate z = {.in = zs, .n = nz, .out = plat_alloc(raw), .cap = raw};
    Image *img = inflate(&z) ? image_new((int)w, (int)h) : 0;
    for (u32 y = 0; img && y < h; y++) {
        u8 *s = z.out + y * (row + 1) + 1, *up = y ? s - row - 1 : 0;
        int filter = s[-1];
        for (usize i = 0; i < row; i++) {            /* the row's filter undone */
            int l = i >= (usize)bpp ? s[i - (usize)bpp] : 0, t = up ? up[i] : 0, c = up && i >= (usize)bpp ? up[i - (usize)bpp] : 0;
            int p = 0;
            if (filter == 1) p = l;
            else if (filter == 2) p = t;
            else if (filter == 3) p = (l + t) / 2;
            else if (filter == 4) {
                int dl = t - c, dt = l - c, dc = dl + dt;
                if (dl < 0) dl = -dl;
                if (dt < 0) dt = -dt;
                if (dc < 0) dc = -dc;
                p = dl <= dt && dl <= dc ? l : dt <= dc ? t : c;
            }
            s[i] = (u8)(s[i] + p);
        }
        for (u32 x = 0; x < w; x++) {
            u32 px;
            if (ch == 1) {
                int v = depth == 8 ? s[x] : s[x * (u32)depth / 8] >> (8 - depth - (int)(x * (u32)depth % 8)) & ((1 << depth) - 1);
                u32 g = (u32)(v * 255 / ((1 << depth) - 1));
                px = type == 3 ? pal[v] : (v == key[0] ? 0 : 0xFF000000u) | g << 16 | g << 8 | g;
            } else {
                const u8 *q = s + x * (u32)ch;
                if (ch == 2) px = (u32)q[1] << 24 | (u32)q[0] << 16 | (u32)q[0] << 8 | q[0];
                else px = (ch == 4 ? (u32)q[3] << 24 : q[0] == key[0] && q[1] == key[1] && q[2] == key[2] ? 0 : 0xFF000000u) |
                          (u32)q[0] << 16 | (u32)q[1] << 8 | q[2];
            }
            img->px[y * w + x] = px;
        }
    }
    plat_free(z.out, raw);
    plat_free(zs, size);
    return img;
}
