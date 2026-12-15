/*
 * Tough Play Games: what the game asks about saves in the cloud and achievements (cloud_* and achievement_* in
 * tough.h). Play Games itself is cloud_play.c (Android) or cloud_try.c (a computer); its news comes in by
 * cloud_got_*, on Android from Java's main thread, so what is kept here is under one lock, and Play Games is
 * never called while it is held. One read or write at a time: its answer waits here until the game takes it.
 */
#include "tough.h"
#include "cloud.h"

static int started;
static volatile i32 ready = -1, busy;                /* busy: a read or write asked for and not answered */
static i32 result;                                   /* the answer not taken yet; 0: none */
static u8 *bytes;                                    /* a read's, plat_alloc's: size bytes */
static int size;
static volatile i32 latch;                           /* 0 free, 1 held, 2 held and someone waits */

static void lock(void) {
    i32 c = 0;
    if (__atomic_compare_exchange_n(&latch, &c, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(&latch, 2, __ATOMIC_ACQUIRE) != 0) plat_wait(&latch, 2);
}
static void unlock(void) {
    if (__atomic_exchange_n(&latch, 0, __ATOMIC_RELEASE) == 2) plat_wake_all(&latch);
}

/* Play Games' rule for a save's name: 1 to 100 of a-z A-Z 0-9 - . _ ~ */
static int good_name(const char *s) {
    int n = 0;
    for (; s && s[n]; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
              c == '_' || c == '~')) return 0;
    }
    return n >= 1 && n <= 100;
}

/* ---------------------------------------------------------------- Play Games tells */
void cloud_got_ready(int state) { __atomic_store_n(&ready, state > 0 ? 1 : -1, __ATOMIC_RELEASE); }

void cloud_got_result(int code, const void *data, int len) {
    u8 *copy = 0;
    if (code == CLOUD_READ && len > 0 && len <= CLOUD_MAX) {
        copy = plat_alloc((usize)len);
        if (copy) mem_copy(copy, data, (usize)len);
    }
    if (code == CLOUD_READ && len <= 0) code = CLOUD_EMPTY;
    else if (code == CLOUD_READ && !copy) code = CLOUD_FAILED;
    else if (code != CLOUD_READ && code != CLOUD_EMPTY && code != CLOUD_WRITTEN) code = CLOUD_FAILED;
    lock();
    u8 *old = bytes;
    int old_size = size;
    bytes = copy;
    size = copy ? len : 0;
    result = code == CLOUD_READ ? len : code;
    unlock();
    plat_free(old, (usize)old_size);                 /* an answer the game never took */
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}

/* ---------------------------------------------------------------- the game asks */
void cloud_start(void) {
    if (started) return;
    started = 1;
    __atomic_store_n(&ready, 0, __ATOMIC_RELEASE);
    games_open();
}

int cloud_ready(void) {
    games_poll();
    return __atomic_load_n(&ready, __ATOMIC_ACQUIRE);
}

void cloud_sign_in(void) {
    games_poll();
    if (!started || __atomic_load_n(&ready, __ATOMIC_ACQUIRE) != -1) return;   /* signed in, or still asking */
    __atomic_store_n(&ready, 0, __ATOMIC_RELEASE);
    games_sign_in();
}

static int may(const char *name) {
    games_poll();
    if (!good_name(name) || __atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 1) return 0;
    i32 free_ = 0;
    return __atomic_compare_exchange_n(&busy, &free_, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

int cloud_read(const char *name) {
    if (!may(name)) return 0;
    games_read(name);
    return 1;
}

int cloud_write(const char *name, const void *data, int len) {
    if (len < 0 || len > CLOUD_MAX || (len && !data)) return 0;
    if (!may(name)) return 0;
    games_write(name, data, len);
    return 1;
}

int cloud_result(void *data, int cap) {
    games_poll();
    lock();
    int r = result;
    u8 *b = bytes;
    int n = size;
    result = 0;
    bytes = 0;
    size = 0;
    unlock();
    if (r > 0 && data && cap > 0) mem_copy(data, b, (usize)(r < cap ? r : cap));
    plat_free(b, (usize)n);
    return r;
}

void achievement_unlock(const char *id) {
    if (started && id && id[0]) games_unlock(id);
}

void achievement_add(const char *id, int steps) {
    if (started && id && id[0] && steps > 0) games_add(id, steps);
}

void achievement_list(void) {
    if (started) games_list();
}
