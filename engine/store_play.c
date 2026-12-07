/*
 * Tough store, Android: Google Play. Google Play takes payments only through its own library (Play Billing),
 * so this shop's other half is Java: org.tough.ToughStore (engine/android/ToughStore.java), which
 * build_android.sh compiles, with the library, only into a game whose code calls store_* - a game that does
 * not has neither this file, the class, the library nor its permission.
 *
 * The class is the app's own, so it is found through the activity's class loader (FindClass on a thread of
 * ours sees only the system's). Its native methods are given to it here (RegisterNatives); they are called
 * on Java's main thread and hand everything to store.c. Its static methods are called from the game's thread
 * and do their work on the main thread.
 */
#include "tough.h"
#include "store.h"

typedef union { i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])
typedef struct { void *callbacks, *vm, *env, *object; } Activity;           /* the start of ANativeActivity */
extern Activity *tough_android_activity;                                     /* platform_android.c */

const char *const shop_memory = "store.dat";                                 /* in the app's own folder */
static void *store_class, *call_buy, *call_consume;

static void *java(void) {                            /* this thread's JNI table (a thread of ours joins Java's machine) */
    void *env = 0, *vm = tough_android_activity ? tough_android_activity->vm : 0;
    if (!vm || JNI(vm, 4, i32 (*)(void *, void **, void *))(vm, &env, 0) != 0) return 0;      /* AttachCurrentThread */
    return env;
}
static int failed(void *env) {
    if (!JNI(env, 228, u8 (*)(void *))(env)) return 0;                                       /* ExceptionCheck */
    JNI(env, 17, void (*)(void *))(env);                                                     /* ExceptionClear */
    return 1;
}
static void *method(void *env, void *obj, const char *name, const char *sig) {
    void *cls = JNI(env, 31, void *(*)(void *, void *))(env, obj);                           /* GetObjectClass */
    void *m = cls ? JNI(env, 33, void *(*)(void *, void *, const char *, const char *))(env, cls, name, sig) : 0;   /* GetMethodID */
    return failed(env) ? 0 : m;
}
static void *static_method(void *env, void *cls, const char *name, const char *sig) {
    void *m = JNI(env, 113, void *(*)(void *, void *, const char *, const char *))(env, cls, name, sig);   /* GetStaticMethodID */
    return failed(env) ? 0 : m;
}
static void *string(void *env, const char *s) {
    void *r = JNI(env, 167, void *(*)(void *, const char *))(env, s);                       /* NewStringUTF */
    return failed(env) ? 0 : r;
}
static void text(void *env, void *js, char *out, usize room) {
    out[0] = 0;
    const char *s = js ? JNI(env, 169, const char *(*)(void *, void *, u8 *))(env, js, 0) : 0;   /* GetStringUTFChars */
    if (!s) return;
    usize n = str_len(s);
    if (n >= room) n = room - 1;
    mem_copy(out, s, n);
    out[n] = 0;
    JNI(env, 170, void (*)(void *, void *, const char *))(env, js, s);                      /* ReleaseStringUTFChars */
}
static void call_static(void *env, void *m, const JValue *args) {
    JNI(env, 143, void (*)(void *, void *, void *, const JValue *))(env, store_class, m, args);   /* CallStaticVoidMethodA */
    failed(env);
}

/* ---------------------------------------------------------------- Java's calls (its main thread) */
static void n_ready(void *env, void *cls, i32 state) { (void)env; (void)cls; store_got_ready(state); }
static void n_price(void *env, void *cls, void *id, void *price) {
    char a[64], b[48];
    (void)cls;
    text(env, id, a, sizeof a);
    text(env, price, b, sizeof b);
    store_got_price(a, b);
}
static void n_list(void *env, void *cls, i32 phase) { (void)env; (void)cls; store_got_list(phase); }
static void n_purchase(void *env, void *cls, void *id, void *token, i32 state, i32 quantity) {
    static char a[64], t[512];                        /* the main thread only */
    (void)cls;
    text(env, id, a, sizeof a);
    text(env, token, t, sizeof t);
    store_got_purchase(a, t, state, quantity);
}
static void n_result(void *env, void *cls, i32 r) { (void)env; (void)cls; store_got_result(r); }
static void n_consumed(void *env, void *cls, void *token) {
    static char t[512];
    (void)cls;
    text(env, token, t, sizeof t);
    store_got_consumed(t);
}

/* ---------------------------------------------------------------- store.c asks (the game's thread) */
void shop_open(const char *products) {
    void *env = java();
    Activity *a = tough_android_activity;
    if (!env || JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { store_got_ready(-1); return; }   /* PushLocalFrame */
    void *get = method(env, a->object, "getClassLoader", "()Ljava/lang/ClassLoader;");
    void *loader = get ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, a->object, get, 0) : 0;   /* CallObjectMethodA */
    if (failed(env)) loader = 0;
    void *load = loader ? method(env, loader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : 0;
    JValue v[2];
    mem_set(v, 0, sizeof v);
    v[0].l = load ? string(env, "org.tough.ToughStore") : 0;
    void *cls = v[0].l ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, loader, load, v) : 0;
    if (failed(env)) cls = 0;
    static const struct { const char *name, *sig; void *fn; } natives[] = {
        {"ready", "(I)V", (void *)n_ready},
        {"price", "(Ljava/lang/String;Ljava/lang/String;)V", (void *)n_price},
        {"list", "(I)V", (void *)n_list},
        {"purchase", "(Ljava/lang/String;Ljava/lang/String;II)V", (void *)n_purchase},
        {"result", "(I)V", (void *)n_result},
        {"consumed", "(Ljava/lang/String;)V", (void *)n_consumed},
    };
    if (cls && JNI(env, 215, i32 (*)(void *, void *, const void *, i32))(env, cls, natives, 6) != 0) {   /* RegisterNatives */
        failed(env);
        cls = 0;
    }
    void *start = cls ? static_method(env, cls, "start", "(Landroid/app/Activity;Ljava/lang/String;)V") : 0;
    call_buy = start ? static_method(env, cls, "buy", "(Landroid/app/Activity;Ljava/lang/String;)V") : 0;
    call_consume = call_buy ? static_method(env, cls, "consume", "(Ljava/lang/String;)V") : 0;
    if (call_consume) {
        store_class = JNI(env, 21, void *(*)(void *, void *))(env, cls);                        /* NewGlobalRef */
        v[0].l = a->object;
        v[1].l = string(env, products);
        call_static(env, start, v);
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    if (!store_class) store_got_ready(-1);
}

void shop_buy(const char *id) {
    void *env = java();
    if (!env || !store_class || JNI(env, 19, i32 (*)(void *, i32))(env, 4) != 0) { store_got_result(STORE_FAILED); return; }
    JValue v[2];
    v[0].l = tough_android_activity->object;         /* the activity of now: a second one may have taken over */
    v[1].l = string(env, id);
    call_static(env, call_buy, v);
    JNI(env, 20, void *(*)(void *, void *))(env, 0);
}

void shop_consume(const char *token) {
    void *env = java();
    if (!env || !store_class || JNI(env, 19, i32 (*)(void *, i32))(env, 4) != 0) return;
    JValue v[1];
    v[0].l = string(env, token);
    call_static(env, call_consume, v);
    JNI(env, 20, void *(*)(void *, void *))(env, 0);
}

void shop_poll(void) {}
