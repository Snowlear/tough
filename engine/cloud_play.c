/*
 * Tough Play Games, Android: Play Games Services v2 (its sign-in, Saved Games, achievements). It is Google's
 * library, so this half's other half is Java: org.tough.ToughCloud (engine/android/ToughCloud.java), which
 * build_android.sh compiles, with the library, only into a game whose code calls cloud_* or achievement_* - a
 * game that does not has neither this file, the class, the library nor its permissions.
 *
 * As in store_play.c: the class is the app's own, so it is found through the activity's class loader; its
 * native methods are given to it here and are called on Java's main thread; its static methods are called from
 * the game's thread and do their work on the main thread.
 */
#include "tough.h"
#include "cloud.h"

typedef union { i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])
typedef struct { void *callbacks, *vm, *env, *object; } Activity;           /* the start of ANativeActivity */
extern Activity *tough_android_activity;                                     /* platform_android.c */

static void *cloud_class, *call_sign_in, *call_read, *call_write, *call_unlock, *call_add, *call_list;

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
static void call_static(void *env, void *m, const JValue *args) {
    JNI(env, 143, void (*)(void *, void *, void *, const JValue *))(env, cloud_class, m, args);   /* CallStaticVoidMethodA */
    failed(env);
}

/* ---------------------------------------------------------------- Java's calls (its main thread) */
static void n_ready(void *env, void *cls, i32 state) { (void)env; (void)cls; cloud_got_ready(state); }
static void n_result(void *env, void *cls, i32 code, void *data) {
    (void)cls;
    i32 n = data ? JNI(env, 171, i32 (*)(void *, void *))(env, data) : 0;                  /* GetArrayLength */
    u8 *b = code == CLOUD_READ && n > 0 && n <= CLOUD_MAX ? plat_alloc((usize)n) : 0;
    if (b) JNI(env, 200, void (*)(void *, void *, i32, i32, void *))(env, data, 0, n, b);   /* GetByteArrayRegion */
    if (code == CLOUD_READ && n > 0 && (!b || failed(env))) code = CLOUD_FAILED;
    cloud_got_result(code, b, b ? n : 0);
    plat_free(b, (usize)n);
}

/* ---------------------------------------------------------------- cloud.c asks (the game's thread) */
void games_open(void) {
    void *env = java();
    Activity *a = tough_android_activity;
    if (!env || JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { cloud_got_ready(-1); return; }   /* PushLocalFrame */
    void *get = method(env, a->object, "getClassLoader", "()Ljava/lang/ClassLoader;");
    void *loader = get ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, a->object, get, 0) : 0;   /* CallObjectMethodA */
    if (failed(env)) loader = 0;
    void *load = loader ? method(env, loader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : 0;
    JValue v[1];
    mem_set(v, 0, sizeof v);
    v[0].l = load ? string(env, "org.tough.ToughCloud") : 0;
    void *cls = v[0].l ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, loader, load, v) : 0;
    if (failed(env)) cls = 0;
    static const struct { const char *name, *sig; void *fn; } natives[] = {
        {"ready", "(I)V", (void *)n_ready},
        {"result", "(I[B)V", (void *)n_result},
    };
    if (cls && JNI(env, 215, i32 (*)(void *, void *, const void *, i32))(env, cls, natives, 2) != 0) {   /* RegisterNatives */
        failed(env);
        cls = 0;
    }
    void *start = cls ? static_method(env, cls, "start", "(Landroid/app/Activity;)V") : 0;
    call_sign_in = start ? static_method(env, cls, "signIn", "(Landroid/app/Activity;)V") : 0;
    call_read = call_sign_in ? static_method(env, cls, "read", "(Landroid/app/Activity;Ljava/lang/String;)V") : 0;
    call_write = call_read ? static_method(env, cls, "write", "(Landroid/app/Activity;Ljava/lang/String;[B)V") : 0;
    call_unlock = call_write ? static_method(env, cls, "unlock", "(Landroid/app/Activity;Ljava/lang/String;)V") : 0;
    call_add = call_unlock ? static_method(env, cls, "increment", "(Landroid/app/Activity;Ljava/lang/String;I)V") : 0;
    call_list = call_add ? static_method(env, cls, "achievements", "(Landroid/app/Activity;)V") : 0;
    if (call_list) {
        cloud_class = JNI(env, 21, void *(*)(void *, void *))(env, cls);                        /* NewGlobalRef */
        v[0].l = a->object;
        call_static(env, start, v);
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    if (!cloud_class) cloud_got_ready(-1);
}

/* a static method of ToughCloud with the activity of now (a second one may have taken over) and up to two more */
static int with(void *m, const char *s, const void *bytes, int len, int number) {
    void *env = java();
    if (!env || !cloud_class || JNI(env, 19, i32 (*)(void *, i32))(env, 4) != 0) return 0;  /* PushLocalFrame */
    JValue v[3];
    mem_set(v, 0, sizeof v);
    v[0].l = tough_android_activity->object;
    int ok = 1;
    if (s) ok = (v[1].l = string(env, s)) != 0;
    if (ok && bytes) {                               /* a byte[]: the bytes are Java's before the call returns */
        v[2].l = JNI(env, 176, void *(*)(void *, i32))(env, len);                           /* NewByteArray */
        ok = v[2].l && !failed(env);
        if (ok && len) JNI(env, 208, void (*)(void *, void *, i32, i32, const void *))(env, v[2].l, 0, len, bytes);   /* SetByteArrayRegion */
        ok = ok && !failed(env);
    } else if (ok && number) {
        v[2].i = number;
    }
    if (ok) call_static(env, m, v);
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    return ok;
}

void games_sign_in(void) {
    if (!with(call_sign_in, 0, 0, 0, 0)) cloud_got_ready(-1);
}
void games_read(const char *name) {
    if (!with(call_read, name, 0, 0, 0)) cloud_got_result(CLOUD_FAILED, 0, 0);
}
void games_write(const char *name, const void *data, int len) {
    static const u8 none[1];
    if (!with(call_write, name, len ? data : none, len, 0)) cloud_got_result(CLOUD_FAILED, 0, 0);
}
void games_unlock(const char *id) { with(call_unlock, id, 0, 0, 0); }
void games_add(const char *id, int steps) { with(call_add, id, 0, 0, steps); }
void games_list(void) { with(call_list, 0, 0, 0, 0); }
void games_poll(void) {}
