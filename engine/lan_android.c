/*
 * Tough local network, Android: a UDP socket of bionic's (the system's C library, which an Android program links
 * anyway), non-blocking, broadcasts allowed, no SO_REUSEADDR (a second copy takes the next port).
 * Many phones drop broadcasts and multicasts arriving on Wi-Fi while the screen's app has not asked for them, to
 * save power: while the socket is open a WifiManager.MulticastLock is held (Java, called from C on the game's
 * thread as the vibrator is). build_android.sh asks for INTERNET, ACCESS_WIFI_STATE and
 * CHANGE_WIFI_MULTICAST_STATE in a game that calls lan_open; without the last the lock is simply not taken.
 */
#include "tough.h"

int  socket(int domain, int type, int protocol);
int  setsockopt(int fd, int level, int name, const void *value, u32 len);
int  bind(int fd, const void *addr, u32 len);
long sendto(int fd, const void *buf, __SIZE_TYPE__ len, int flags, const void *addr, u32 alen);
long recvfrom(int fd, void *buf, __SIZE_TYPE__ len, int flags, void *addr, u32 *alen);
int  close(int fd);
struct ifaddrs { struct ifaddrs *next; char *name; unsigned flags; void *addr, *netmask, *broadaddr, *data; };
int  getifaddrs(struct ifaddrs **list);             /* bionic, Android 7 and later */
void freeifaddrs(struct ifaddrs *list);
int *__errno(void);

typedef struct { u16 family, port; u32 addr; u8 zero[8]; } Addr;   /* sockaddr_in: network order */
enum { AF_INET = 2, SOCK_DGRAM = 2, SOCK_NONBLOCK = 0x800, SOCK_CLOEXEC = 0x80000, SOL_SOCKET = 1, SO_BROADCAST = 6,
       E_INTR = 4 };

static int sock = -1, bound;

static u16 net16(int v) { return (u16)(((v & 0xFF) << 8) | ((v >> 8) & 0xFF)); }
static u32 net32(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }

/* ---------------------------------------------------------------- the Wi-Fi multicast lock (Java) */
typedef union { u8 z; i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])
typedef struct { void *callbacks, *vm, *env, *object; } Activity;           /* the start of ANativeActivity */
extern Activity *tough_android_activity;                                     /* platform_android.c */

static void *lock_env, *lock_obj, *lock_release;

static int j_failed(void *env) {
    if (!JNI(env, 228, u8 (*)(void *))(env)) return 0;                                       /* ExceptionCheck */
    JNI(env, 17, void (*)(void *))(env);                                                     /* ExceptionClear */
    return 1;
}
static void *j_method(void *env, void *obj, const char *name, const char *sig) {
    void *cls = JNI(env, 31, void *(*)(void *, void *))(env, obj);                          /* GetObjectClass */
    void *m = cls ? JNI(env, 33, void *(*)(void *, void *, const char *, const char *))(env, cls, name, sig) : 0;   /* GetMethodID */
    return j_failed(env) ? 0 : m;
}
static void *j_call(void *env, void *obj, void *m, const JValue *args) {
    void *r = JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, obj, m, args);   /* CallObjectMethodA */
    return j_failed(env) ? 0 : r;
}
static void j_void(void *env, void *obj, void *m, const JValue *args) {
    JNI(env, 63, void (*)(void *, void *, void *, const JValue *))(env, obj, m, args);      /* CallVoidMethodA */
    j_failed(env);
}

/* context.getApplicationContext().getSystemService("wifi").createMulticastLock("tough").acquire() */
static void lock_take(void) {
    Activity *act = tough_android_activity;
    void *env = 0;
    if (lock_obj || !act || JNI(act->vm, 4, i32 (*)(void *, void **, void *))(act->vm, &env, 0) != 0 || !env) return;   /* AttachCurrentThread */
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { j_failed(env); return; }                                 /* PushLocalFrame */
    void *m = j_method(env, act->object, "getApplicationContext", "()Landroid/content/Context;");
    void *ctx = m ? j_call(env, act->object, m, 0) : 0;
    JValue a;
    a.j = 0;
    a.l = ctx ? JNI(env, 167, void *(*)(void *, const char *))(env, "wifi") : 0;                                       /* NewStringUTF */
    if (ctx && j_failed(env)) a.l = 0;
    m = a.l ? j_method(env, ctx, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;") : 0;
    void *wifi = m ? j_call(env, ctx, m, &a) : 0;
    a.l = wifi ? JNI(env, 167, void *(*)(void *, const char *))(env, "tough") : 0;
    if (wifi && j_failed(env)) a.l = 0;
    m = a.l ? j_method(env, wifi, "createMulticastLock", "(Ljava/lang/String;)Landroid/net/wifi/WifiManager$MulticastLock;") : 0;
    void *lock = m ? j_call(env, wifi, m, &a) : 0;
    void *acquire = lock ? j_method(env, lock, "acquire", "()V") : 0;
    void *release = lock ? j_method(env, lock, "release", "()V") : 0;
    if (acquire && release) {
        JNI(env, 63, void (*)(void *, void *, void *, const JValue *))(env, lock, acquire, 0);                        /* CallVoidMethodA */
        if (!j_failed(env)) {                        /* without the permission: an exception, put out; no lock */
            lock_obj = JNI(env, 21, void *(*)(void *, void *))(env, lock);                                             /* NewGlobalRef */
            lock_env = env;
            lock_release = release;
        }
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                                                   /* PopLocalFrame */
}

static void lock_give_back(void) {
    if (!lock_obj) return;
    j_void(lock_env, lock_obj, lock_release, 0);
    JNI(lock_env, 22, void (*)(void *, void *))(lock_env, lock_obj);                                                  /* DeleteGlobalRef */
    lock_obj = 0;
}

/* ---------------------------------------------------------------- the socket */
int lan_open(int port) {
    if (sock >= 0) return bound;
    if (port <= 0 || port > 65535 - LAN_PORTS) return 0;
    for (int p = port; p < port + LAN_PORTS; p++) {
        int s = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 17);
        if (s < 0) return 0;                         /* no INTERNET permission, or no network stack */
        i32 yes = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &yes, 4);
        Addr a;
        mem_set(&a, 0, sizeof a);
        a.family = AF_INET;
        a.port = net16(p);
        if (bind(s, &a, sizeof a) == 0) {
            sock = s;
            bound = p;
            lock_take();
            return p;
        }
        close(s);
    }
    return 0;
}

static int send_one(u32 addr, int port, const void *data, int len) {
    if (sock < 0) return 0;
    Addr a;
    mem_set(&a, 0, sizeof a);
    a.family = AF_INET;
    a.port = net16(port);
    a.addr = net32(addr);
    return sendto(sock, data, (__SIZE_TYPE__)len, 0, &a, sizeof a) == len;
}

/* every IPv4 address of an interface that is up: wlan0 (Wi-Fi), ap0 / swlan0 (this phone's hotspot), rmnet (mobile) */
static int find_addresses(u32 *addr, u32 *mask, int max) {
    struct ifaddrs *list = 0;
    int n = 0;
    if (getifaddrs(&list) != 0) return 0;
    for (struct ifaddrs *i = list; i && n < max; i = i->next) {
        const Addr *a = i->addr, *m = i->netmask;
        if (!a || !m || a->family != AF_INET || !(i->flags & 1)) continue;   /* IFF_UP */
        addr[n] = net32(a->addr);
        mask[n] = net32(m->addr);
        n++;
    }
    freeifaddrs(list);
    return n;
}

#include "lan_all.h"

int lan_recv(void *buf, int cap, u32 *addr, int *port) {
    if (sock < 0) return -1;
    for (;;) {
        Addr a;
        u32 alen = sizeof a;
        mem_set(&a, 0, sizeof a);
        long n = recvfrom(sock, buf, (__SIZE_TYPE__)cap, 0, &a, &alen);
        if (n < 0 && *__errno() == E_INTR) continue;
        if (n < 0) return 0;                         /* EAGAIN: nothing waiting */
        if (addr) *addr = net32(a.addr);
        if (port) *port = net16(a.port);
        return (int)n;
    }
}

void lan_close(void) {
    if (sock >= 0) close(sock);
    sock = -1;
    bound = 0;
    lock_give_back();
}
