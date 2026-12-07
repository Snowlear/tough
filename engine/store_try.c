/*
 * Tough store, on a computer: no shop (store_ready() is -1), so a game made for phones runs here with its
 * purchases out of the way, and a game shipped for computers sells nothing by mistake.
 * Started with --store-test it is a pretend shop instead, for trying the game's own screens: every product
 * costs $0.99, a purchase is answered half a second later, and what it sold is kept in store-test.txt next
 * to the program until used up (--store-reset forgets it all). --store-answer=cancel|fail answers that way;
 * --store-answer=wait says "to be paid later" and comes in as paid 5 seconds after.
 * Everything happens on the game's thread: store.c gives it a moment (shop_poll) in each store_* call.
 */
#include "tough.h"
#include "store.h"

#define SOLD 64
#define FILE_NAME "store-test.txt"

const char *const shop_memory = 0;                   /* nothing to remember: the pretend shop keeps its own file */
static int open_shop, serial;
static struct { char id[64], token[32]; } sold[SOLD];   /* sold and not used up */
static int sold_count;
static char asked[64], later[64];
static i64 answer_at, paid_at;

static int same(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}
static int word(const char *a, const char *w) {     /* plat_arg gives the rest of the command line */
    while (*w && *a == *w) a++, w++;
    return !*w && (!*a || *a == ' ' || *a == '"');
}
static void copy(char *dst, const char *src, usize room) {
    usize n = str_len(src);
    if (n >= room) n = room - 1;
    mem_copy(dst, src, n);
    dst[n] = 0;
}

static void keep(void) {
    static char text[SOLD * 100];
    usize n = 0;
    for (int i = 0; i < sold_count; i++) {
        usize a = str_len(sold[i].id), b = str_len(sold[i].token);
        mem_copy(text + n, sold[i].id, a);
        text[n + a] = ' ';
        mem_copy(text + n + a + 1, sold[i].token, b);
        text[n + a + 1 + b] = '\n';
        n += a + b + 2;
    }
    plat_write_file(plat_beside_exe(FILE_NAME), text, n);
}

static void load(void) {
    usize size = 0;
    char *f = plat_read_file(plat_beside_exe(FILE_NAME), &size);
    if (!f) return;
    for (char *p = f; *p && sold_count < SOLD;) {
        char *end = p, *space = 0;
        while (*end && *end != '\n') {
            if (*end == ' ' && !space) space = end;
            end++;
        }
        char next = *end;
        *end = 0;
        if (space) {
            *space = 0;
            copy(sold[sold_count].id, p, sizeof sold[0].id);
            copy(sold[sold_count].token, space + 1, sizeof sold[0].token);
            sold_count++;
            i64 k = str_to_int(space + 1 + 5);        /* "test-N": the next is above every N kept */
            if (k > serial) serial = (int)k;
        }
        p = next ? end + 1 : end;
    }
    plat_free(f, size + 1);
}

static void tell_all(void) {                         /* the full list, as Google Play gives it */
    store_got_list(0);
    for (int i = 0; i < sold_count; i++) store_got_purchase(sold[i].id, sold[i].token, 1, 1);
    store_got_list(1);
}

void shop_open(const char *products) {
    open_shop = plat_has_arg("--store-test");
    if (!open_shop) { store_got_ready(-1); return; }
    if (plat_has_arg("--store-reset")) plat_write_file(plat_beside_exe(FILE_NAME), "", 0);
    else load();
    for (const char *p = products; *p;) {            /* "id kind\n" */
        char id[64];
        usize n = 0;
        while (p[n] && p[n] != ' ' && p[n] != '\n') n++;
        copy(id, p, n + 1 < sizeof id ? n + 1 : sizeof id);
        store_got_price(id, "$0.99");
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    store_got_ready(1);
    tell_all();
}

void shop_buy(const char *id) {
    copy(asked, id, sizeof asked);
    answer_at = plat_now_us() + 500000;
}

static void sell(const char *id) {
    if (sold_count >= SOLD) { store_got_result(STORE_FAILED); return; }
    const char *n = str_int(++serial);
    copy(sold[sold_count].id, id, sizeof sold[0].id);
    copy(sold[sold_count].token, "test-", sizeof sold[0].token);
    copy(sold[sold_count].token + 5, n, sizeof sold[0].token - 5);
    sold_count++;
    keep();
    store_got_purchase(id, sold[sold_count - 1].token, 1, 1);
    store_got_result(STORE_BOUGHT);
}

void shop_poll(void) {
    i64 now = answer_at || paid_at ? plat_now_us() : 0;
    if (paid_at && now >= paid_at) {                 /* a payment made later, at a shop */
        paid_at = 0;
        sell(later);
    }
    if (!answer_at || now < answer_at) return;
    answer_at = 0;
    const char *a = plat_arg("--store-answer=");
    if (a && word(a, "cancel")) store_got_result(STORE_CANCELLED);
    else if (a && word(a, "fail")) store_got_result(STORE_FAILED);
    else if (a && word(a, "wait")) { store_got_result(STORE_WAITING); copy(later, asked, sizeof later); paid_at = now + 5000000; }
    else sell(asked);
}

void shop_consume(const char *token) {
    for (int i = 0; i < sold_count; i++)
        if (same(sold[i].token, token)) {
            sold[i] = sold[--sold_count];
            keep();
            break;
        }
    store_got_consumed(token);
}
