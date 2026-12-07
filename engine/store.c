/*
 * Tough store: what the game sells, what the player owns, what is still to be handed out (store_* in tough.h).
 * The shop itself is store_play.c (Google Play) or store_try.c (a computer); its news comes in by store_got_*,
 * on Android from Java's main thread, so everything here is under one lock. Nothing here calls the shop while
 * holding it: a shop may answer at once, from inside the call.
 *
 * A used-up product (STORE_USES) is a purchase that waits until the game takes it; then its token goes on the
 * "given" list, written to the memory file before the shop is told to use it up, and leaves the list once the
 * shop says it has. A purchase that comes in again while its token is on that list (the shop was not reached,
 * the game ended first) is only used up again, never handed out twice.
 * What the player owns is remembered in the same file, for a phone that cannot reach the shop: the last
 * complete list the shop gave stands until the next one.
 */
#include "tough.h"
#include "store.h"

#define ITEMS 64
#define TOKENS 32
#define TOKEN 512                                    /* Google Play's tokens are a few hundred letters */

typedef struct { char id[64], price[48]; u8 kind, owned, seen; } Item;
typedef struct { char id[64], token[TOKEN]; i32 quantity; u8 seen; } Bought;   /* a used-up purchase, not handed out */

static Item items[ITEMS];
static int item_count, started, ready, result, buying, listing;
static Bought waiting[TOKENS];
static int waiting_count;
static char given[TOKENS][TOKEN];                    /* handed out, the shop not yet sure it is used up */
static int given_count;
static volatile i32 latch;                           /* 0 free, 1 held, 2 held and someone waits */

static void lock(void) {
    i32 c = 0;
    if (__atomic_compare_exchange_n(&latch, &c, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(&latch, 2, __ATOMIC_ACQUIRE) != 0) plat_wait(&latch, 2);
}
static void unlock(void) {
    if (__atomic_exchange_n(&latch, 0, __ATOMIC_RELEASE) == 2) plat_wake_all(&latch);
}

static int same(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}
static void copy(char *dst, const char *src, usize room) {
    usize n = str_len(src);
    if (n >= room) n = room - 1;
    mem_copy(dst, src, n);
    dst[n] = 0;
}
static int find(const char *id) {
    for (int i = 0; i < item_count; i++)
        if (same(items[i].id, id)) return i;
    return -1;
}
static int given_at(const char *token) {
    for (int i = 0; i < given_count; i++)
        if (same(given[i], token)) return i;
    return -1;
}

/* ---------------------------------------------------------------- the memory file: "own <id>" and "given <token>" lines */
static char text[ITEMS * 72 + TOKENS * (TOKEN + 8)];

static usize put(usize n, const char *a, const char *b) {
    usize k = str_len(a), m = str_len(b);
    if (n + k + m + 1 > sizeof text) return n;
    mem_copy(text + n, a, k);
    mem_copy(text + n + k, b, m);
    text[n + k + m] = '\n';
    return n + k + m + 1;
}
static void remember(void) {                         /* under the lock */
    if (!shop_memory) return;
    usize n = 0;
    for (int i = 0; i < item_count; i++)
        if (items[i].owned) n = put(n, "own ", items[i].id);
    for (int i = 0; i < given_count; i++) n = put(n, "given ", given[i]);
    plat_write_file(shop_memory, text, n);
}
static void recall(void) {
    usize size = 0;
    char *f = shop_memory ? plat_read_file(shop_memory, &size) : 0;
    if (!f) return;
    for (char *p = f; *p;) {
        char *end = p;
        while (*end && *end != '\n') end++;
        char keep = *end;
        *end = 0;
        if (p[0] == 'o' && p[1] == 'w' && p[2] == 'n' && p[3] == ' ') {
            int i = find(p + 4);
            if (i >= 0 && items[i].kind != STORE_USES) items[i].owned = 1;
        } else if (str_find(p, "given ") == 0 && given_count < TOKENS) {
            copy(given[given_count++], p + 6, TOKEN);
        }
        p = keep ? end + 1 : end;
    }
    plat_free(f, size + 1);
}

/* ---------------------------------------------------------------- the game asks */
void store_start(const StoreItem *list, int count) {
    static char products[ITEMS * 72];
    if (started) return;
    started = 1;
    usize n = 0;
    for (int i = 0; i < count && item_count < ITEMS; i++) {
        if (!list[i].id || !list[i].id[0] || list[i].kind < STORE_ONCE || list[i].kind > STORE_SUB) continue;
        Item *it = &items[item_count++];
        copy(it->id, list[i].id, sizeof it->id);
        it->kind = (u8)list[i].kind;
        usize k = str_len(it->id);
        mem_copy(products + n, it->id, k);
        products[n + k] = ' ';
        products[n + k + 1] = (char)('0' + it->kind);
        products[n + k + 2] = '\n';
        n += k + 3;
    }
    products[n] = 0;
    recall();
    shop_open(products);
}

int store_ready(void) {
    shop_poll();
    return __atomic_load_n(&ready, __ATOMIC_ACQUIRE);
}

const char *store_price(const char *id) {
    shop_poll();
    lock();
    int i = find(id);
    const char *p = i >= 0 && items[i].price[0] ? items[i].price : 0;
    unlock();
    return p;
}

int store_buy(const char *id) {
    shop_poll();
    lock();
    int i = find(id), ok = i >= 0 && ready == 1 && !buying && items[i].price[0] &&
                           !(items[i].kind != STORE_USES && items[i].owned);
    if (ok) {
        buying = 1;
        result = 0;
    }
    unlock();
    if (ok) shop_buy(id);
    return ok;
}

int store_result(void) {
    shop_poll();
    lock();
    int r = result;
    result = 0;
    unlock();
    return r;
}

int store_owned(const char *id) {
    shop_poll();
    lock();
    int i = find(id), r = i >= 0 && items[i].kind != STORE_USES && items[i].owned;
    unlock();
    return r;
}

int store_take(const char *id) {
    static char tell[TOKENS][TOKEN];
    int told = 0, n = 0;
    shop_poll();
    lock();
    for (int i = 0; i < waiting_count;) {
        if (!same(waiting[i].id, id) || given_count >= TOKENS) { i++; continue; }
        n += waiting[i].quantity;
        copy(given[given_count++], waiting[i].token, TOKEN);
        copy(tell[told++], waiting[i].token, TOKEN);
        waiting[i] = waiting[--waiting_count];
    }
    if (told) remember();                            /* on the disk before the shop hears of it */
    unlock();
    for (int i = 0; i < told; i++) shop_consume(tell[i]);
    return n;
}

/* ---------------------------------------------------------------- the shop tells */
void store_got_ready(int state) { __atomic_store_n(&ready, state, __ATOMIC_RELEASE); }

void store_got_price(const char *id, const char *price) {
    lock();
    int i = find(id);
    if (i >= 0) copy(items[i].price, price, sizeof items[i].price);
    unlock();
}

void store_got_list(int phase) {
    lock();
    if (phase == 0) {
        listing = 1;
        for (int i = 0; i < item_count; i++) items[i].seen = 0;
        for (int i = 0; i < waiting_count; i++) waiting[i].seen = 0;
    } else if (phase == 1 && listing) {              /* the whole truth: what is not on it is not the player's */
        listing = 0;
        for (int i = 0; i < item_count; i++)
            if (items[i].kind != STORE_USES) items[i].owned = items[i].seen;
        for (int i = 0; i < waiting_count;)
            if (!waiting[i].seen) waiting[i] = waiting[--waiting_count];
            else i++;
        remember();
    } else {
        listing = 0;
    }
    unlock();
}

void store_got_purchase(const char *id, const char *token, int state, int quantity) {
    int again = 0;
    lock();
    int i = find(id);
    if (i >= 0 && state == 1) {                      /* paid (one still to be paid is nothing yet) */
        if (items[i].kind != STORE_USES) {
            items[i].seen = 1;
            if (!items[i].owned) {
                items[i].owned = 1;
                if (!listing) remember();
            }
        } else if (given_at(token) >= 0) {
            again = 1;                               /* handed out already: only to be used up */
        } else {
            int w = 0;
            while (w < waiting_count && !same(waiting[w].token, token)) w++;
            if (w == waiting_count && waiting_count < TOKENS) {
                waiting_count++;
                copy(waiting[w].id, id, sizeof waiting[w].id);
                copy(waiting[w].token, token, TOKEN);
                waiting[w].quantity = quantity > 0 ? quantity : 1;
            }
            if (w < waiting_count) waiting[w].seen = 1;
        }
    }
    unlock();
    if (again) shop_consume(token);
}

void store_got_result(int r) {
    lock();
    result = r;
    buying = 0;
    unlock();
}

void store_got_consumed(const char *token) {
    lock();
    int g = given_at(token);
    if (g >= 0) {
        copy(given[g], given[given_count - 1], TOKEN);
        given_count--;
        remember();
    }
    unlock();
}
