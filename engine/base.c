/* Tough base: memory, strings, integer math, random numbers. Replaces the C library. */
#include "tough.h"

/* The compiler may emit calls to these for struct copies and zeroing, so they keep their C names. */
void *memset(void *dst, int value, __SIZE_TYPE__ n) {   /* the compiler's own size: 32 bits on a 32-bit phone */
    u8 *d = (u8 *)dst;
    while (n--) *d++ = (u8)value;
    return dst;
}

void *memcpy(void *dst, const void *src, __SIZE_TYPE__ n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *mem_set(void *dst, int value, usize n) { return memset(dst, value, (__SIZE_TYPE__)n); }

/* eight bytes at a time, wherever they lie: a 32-bit ARM chip refuses a 64-bit load from an address the
 * compiler was told is aligned when it is not, so it is told the truth */
typedef u64 __attribute__((aligned(1), may_alias)) u64_anywhere;
void *mem_copy(void *dst, const void *src, usize n) {
    u64_anywhere *d = (u64_anywhere *)dst;
    const u64_anywhere *s = (const u64_anywhere *)src;
    usize words = n / 8;
    while (words--) *d++ = *s++;
    return memcpy(d, s, (__SIZE_TYPE__)(n % 8));
}

void mem_fill32(u32 *dst, u32 value, usize count) {
    while (count--) *dst++ = value;
}

usize str_len(const char *s) {
    usize n = 0;
    while (s[n]) n++;
    return n;
}

int str_find(const char *hay, const char *needle) {
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) j++;
        if (!needle[j]) return i;
    }
    return -1;
}

const char *str_int(i64 v) {
    static char buf[24];
    char *p = buf + sizeof buf - 1;
    u64 u = v < 0 ? (u64)0 - (u64)v : (u64)v;
    *p = 0;
    do {
        *--p = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (v < 0) *--p = '-';
    return p;
}

const char *str_fixed(i64 v, int decimals, i64 scale) {
    static char buf[40];
    i64 mul = 1;
    for (int i = 0; i < decimals; i++) mul *= 10;
    i64 q = (abs64(v) * mul + scale / 2) / scale;
    const char *whole = str_int(q / mul);
    usize n = 0;
    if (v < 0 && q) buf[n++] = '-';
    while (*whole) buf[n++] = *whole++;
    if (decimals > 0) {
        buf[n++] = '.';
        i64 frac = q % mul;
        for (i64 d = mul / 10; d > 0; d /= 10) buf[n++] = (char)('0' + frac / d % 10);
    }
    buf[n] = 0;
    return buf;
}

i64 str_to_int(const char *s) {
    int neg = *s == '-';
    i64 v = 0;
    if (neg) s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

i64 isqrt(i64 n) {
    if (n <= 0) return 0;
    i64 x = n, y = (x + 1) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

static u64 rng = 0x2545F4914F6CDD1DULL;

void rand_seed(u64 s) { rng = s ? s : 1; }

u64 rand_u64(void) {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

i64 rand_range(i64 lo, i64 hi) { return lo + (i64)(rand_u64() % (u64)(hi - lo + 1)); }
