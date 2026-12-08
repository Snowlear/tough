/*
 * Tough ads: what the game asks about them (ads_* in tough.h). The ads themselves are ads_admob.c (Google's
 * AdMob, on Android) or ads_try.c (a computer); their news comes in by ads_got_*, on Android from Java's main
 * thread, so each thing kept here is one number, read and written whole.
 * The network does the work by itself: it asks the player what the law wants asked, then keeps one ad of each
 * kind loaded. Here is only what the game sees of it.
 */
#include "tough.h"
#include "ads.h"

static volatile i32 state, ready[ADS_BANNER + 1], showing, result, strip, choices;
static int started, strip_where;

static i32 get(volatile i32 *v) { return __atomic_load_n(v, __ATOMIC_ACQUIRE); }
static void set(volatile i32 *v, i32 x) { __atomic_store_n(v, x, __ATOMIC_RELEASE); }

/* ---------------------------------------------------------------- the network tells */
void ads_got_state(int s) { set(&state, s); }
void ads_got_ready(int kind, int r) {
    if (kind >= ADS_FULL && kind <= ADS_BANNER) set(&ready[kind], r != 0);
}
void ads_got_result(int r) {
    set(&result, r);
    set(&showing, 0);
}
void ads_got_strip(int height) { set(&strip, height > 0 ? height : 0); }
void ads_got_choices(int needed) { set(&choices, needed != 0); }

/* ---------------------------------------------------------------- the game asks */
void ads_start(const AdsUnit *units, int count, const char *options) {
    static char setup[1024];
    if (started) return;
    started = 1;
    usize n = 0;
    for (int i = 0; i < count; i++) {                /* "unit KIND ID" */
        const char *u = units[i].unit;
        if (!u || !u[0] || units[i].kind < ADS_FULL || units[i].kind > ADS_BANNER) continue;
        usize k = str_len(u);
        if (n + k + 8 >= sizeof setup) break;
        mem_copy(setup + n, "unit ", 5);
        setup[n + 5] = (char)('0' + units[i].kind);
        setup[n + 6] = ' ';
        mem_copy(setup + n + 7, u, k);
        setup[n + 7 + k] = '\n';
        n += k + 8;
    }
    for (const char *p = options; p && *p;) {        /* each word a line */
        while (*p == ' ') p++;
        usize k = 0;
        while (p[k] && p[k] != ' ') k++;
        if (!k || n + k + 1 >= sizeof setup) break;
        mem_copy(setup + n, p, k);
        setup[n + k] = '\n';
        n += k + 1;
        p += k;
    }
    setup[n] = 0;
    adnet_open(setup);
}

int ads_state(void) {
    adnet_poll();
    return get(&state);
}

int ads_ready(int kind) {
    adnet_poll();
    if (kind < ADS_FULL || kind > ADS_BANNER || get(&state) != 1) return 0;
    if (kind != ADS_BANNER && get(&showing)) return 0;
    return get(&ready[kind]);
}

int ads_show(int kind) {
    if ((kind != ADS_FULL && kind != ADS_REWARD) || !ads_ready(kind)) return 0;
    set(&ready[kind], 0);
    set(&result, 0);
    set(&showing, kind);
    adnet_show(kind);
    return 1;
}

int ads_showing(void) {
    adnet_poll();
    return get(&showing) != 0;
}

int ads_result(void) {
    adnet_poll();
    return __atomic_exchange_n(&result, 0, __ATOMIC_ACQ_REL);
}

void ads_banner(int where) {
    if (where != ADS_BOTTOM && where != ADS_TOP) where = 0;
    if (!started || where == strip_where) return;
    strip_where = where;
    adnet_strip(where);
}

int ads_banner_height(void) {                        /* the network counts the window's pixels, the game the frame's */
    adnet_poll();
    int scale = tough_pixel_scale > 0 ? tough_pixel_scale : 1;
    return strip_where ? (get(&strip) + scale - 1) / scale : 0;
}

int ads_privacy(void) {
    adnet_poll();
    return get(&choices);
}

void ads_privacy_show(void) {
    if (started) adnet_choices();
}
