/*
 * Tough network: a small HTTPS POST in the background (net_* in tough.h), for a game that sends something to its
 * own server now and then. The game's thread puts a send in a slot and gets its id; a thread of the network's
 * own, started at the first send, takes the waiting ones oldest first and has the system send each (net.h),
 * waiting for its answer; the game asks by the id until the answer is there. The slots are shared by the two
 * threads, under one lock; the system is never called while it is held.
 * A send not answered 30 seconds after net_post counts as failed (-1), whatever the system is still doing: each
 * system has time limits of its own, and some count them again for each address they try. Its slot stays taken
 * until the system lets go of it.
 */
#include "tough.h"
#include "net.h"

#define SENDS 8
#define URL_ROOM 2048
#define TYPE_ROOM 128
#define BODY_MAX (1 << 20)
#define GIVE_UP_US 30000000
#define GET_US 10000000

enum { FREE, WAITING, SENDING, DONE, DROPPED };       /* DROPPED: given up on, the system still sending it */

typedef struct {
    i32 id, state, status;
    i64 posted;                                      /* plat_now_us() at net_post */
    u8 *body;                                        /* a copy, plat_alloc's, len bytes (0 when len is 0) */
    int len;
    int get, received;
    u8 reply[NET_GET_MAX];
    char url[URL_ROOM], type[TYPE_ROOM];
} Send;

static Send sends[SENDS];
static i32 last_id, ready;                           /* ready: 0 not asked yet, 1 the sender runs, -1 none here */
static volatile i32 latch;                           /* 0 free, 1 held, 2 held and someone waits */
static volatile i32 work;                            /* counts the sends put in: the sender sleeps while it stays */

static void lock(void) {
    i32 c = 0;
    if (__atomic_compare_exchange_n(&latch, &c, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(&latch, 2, __ATOMIC_ACQUIRE) != 0) plat_wait(&latch, 2);
}
static void unlock(void) {
    if (__atomic_exchange_n(&latch, 0, __ATOMIC_RELEASE) == 2) plat_wake_all(&latch);
}

/* ---------------------------------------------------------------- the sender's thread */
static void sender(void *arg) {
    (void)arg;
    for (;;) {
        i32 seen = __atomic_load_n(&work, __ATOMIC_ACQUIRE);
        Send *s = 0;
        lock();
        for (int i = 0; i < SENDS; i++)
            if (sends[i].state == WAITING && (!s || sends[i].id < s->id)) s = &sends[i];
        if (s) s->state = SENDING;                   /* from here the game's thread reads only its state */
        unlock();
        if (!s) {
            plat_wait(&work, seen);
            continue;
        }
        int status;
#ifdef __ANDROID__
        if (s->get) {
            i64 deadline = s->posted + GET_US;
            status = plat_now_us() >= deadline ? -1 : netio_get(s->url, s->reply, &s->received, deadline);
            if (plat_now_us() >= deadline) status = -1;
        } else
#endif
        status = netio_post(s->url, s->type, s->body, s->len);
        u8 *body = s->body;
        usize size = (usize)s->len;
        lock();
        s->body = 0;
        if (s->state == DROPPED) {
            s->state = FREE;
        } else {
            s->status = status >= 100 && status <= 599 ? status : -1;
            s->state = DONE;
        }
        unlock();
        plat_free(body, size);
    }
}

/* ---------------------------------------------------------------- the game asks */
static int https(const char *url) {
    const char *w = "https://";
    while (*w && (*url | 0x20) == *w) url++, w++;   /* the scheme in any case: HTTPS:// too */
    return !*w && *url && *url != '/';
}

static int enqueue(const char *url, const char *content_type, const void *body, int len, int get) {
    if (!ready) ready = netio_open() && plat_thread_start(sender, 0, 1 << 20) ? 1 : -1;
    const char *type = content_type && content_type[0] ? content_type : "application/octet-stream";
    if (ready < 0 || !url || !https(url) || str_len(url) >= URL_ROOM || str_len(type) >= TYPE_ROOM) return 0;
    if (len < 0 || len > BODY_MAX || (len && !body)) return 0;
    for (const char *p = url; *p; p++)
        if ((u8)*p <= ' ') return 0;                 /* a space or a line break: not an address */
    for (const char *p = type; *p; p++)
        if ((u8)*p < ' ') return 0;                  /* a line break would end the header */
    u8 *copy = len ? plat_alloc((usize)len) : 0;
    if (len && !copy) return 0;
    if (len) mem_copy(copy, body, (usize)len);
    int id = 0;
    lock();
    for (int i = 0; i < SENDS; i++) {
        Send *s = &sends[i];
        if (s->state != FREE) continue;
        if (last_id == 0x7FFFFFFF) last_id = 0;
        id = s->id = ++last_id;
        s->status = 0;
        s->posted = plat_now_us();
        s->body = copy;
        s->len = len;
        s->get = get;
        s->received = 0;
        mem_copy(s->url, url, str_len(url) + 1);
        mem_copy(s->type, type, str_len(type) + 1);
        s->state = WAITING;
        break;
    }
    unlock();
    if (!id) {                                       /* SENDS going on already */
        plat_free(copy, (usize)len);
        return 0;
    }
    __atomic_add_fetch(&work, 1, __ATOMIC_RELEASE);
    plat_wake_all(&work);
    return id;
}

int net_post(const char *url, const char *content_type, const void *body, int len) {
    return enqueue(url, content_type, body, len, 0);
}

int net_get(const char *url) {
#ifdef __ANDROID__
    return enqueue(url, 0, 0, 0, 1);
#else
    (void)url;
    return 0;
#endif
}

static int poll_send(int id, int get, void *body, int cap, int *len) {
    int r = -1;
    u8 *drop = 0;
    usize size = 0;
    if (id <= 0) return -1;
    lock();
    for (int i = 0; i < SENDS; i++) {
        Send *s = &sends[i];
        if (s->id != id || s->state == FREE || s->state == DROPPED) continue;
        if (s->get != get) break;
        int late = plat_now_us() - s->posted > (get ? GET_US : GIVE_UP_US);
        if (s->state == DONE) {
            r = s->status;
            if (get && r == 200) {
                if (s->received < 0 || s->received > NET_GET_MAX || s->received > cap) r = -1;
                else {
                    *len = s->received;
                    if (*len) mem_copy(body, s->reply, (usize)*len);
                }
            }
            s->state = FREE;
            s->id = 0;
        } else if (late && s->state == WAITING) {    /* never went out: the slot is free at once */
            drop = s->body;
            size = (usize)s->len;
            s->body = 0;
            s->state = FREE;
            s->id = 0;
        } else if (late) {                           /* the sender frees it once the system lets go */
            s->state = DROPPED;
            s->id = 0;
        } else {
            r = 0;
        }
        break;
    }
    unlock();
    plat_free(drop, size);
    return r;
}

int net_result(int id) { return poll_send(id, 0, 0, 0, 0); }
int net_get_result(int id, void *body, int cap, int *len) {
    if (!len) return -1;
    *len = 0;
    if (cap < 0 || (!body && cap)) return -1;
    return poll_send(id, 1, body, cap, len);
}
