/*
 * Tough ads, Android: Google's AdMob, with the form that asks the player first (Google's User Messaging
 * Platform). Both are Google's libraries, so this network's other half is Java: org.tough.ToughAds
 * (engine/android/ToughAds.java), which build_android.sh compiles, with the libraries, only into a game whose
 * code calls ads_* - a game that does not has neither this file, the class, the libraries nor their permissions.
 *
 * As in store_play.c: the class is the app's own, so it is found through the activity's class loader; its
 * native methods are given to it here and are called on Java's main thread; its static methods are called
 * from the game's thread and do their work on the main thread.
 */
#include "tough.h"
#include "ads.h"

typedef union { i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])
typedef struct { void *callbacks, *vm, *env, *object; } Activity;           /* the start of ANativeActivity */
extern Activity *tough_android_activity;                                     /* platform_android.c */

static void *ads_class, *call_show, *call_place, *call_choices;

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
    JNI(env, 143, void (*)(void *, void *, void *, const JValue *))(env, ads_class, m, args);   /* CallStaticVoidMethodA */
    failed(env);
}

/* ---------------------------------------------------------------- Java's calls (its main thread) */
static void n_state(void *env, void *cls, i32 s) { (void)env; (void)cls; ads_got_state(s); }
static void n_ready(void *env, void *cls, i32 kind, i32 r) { (void)env; (void)cls; ads_got_ready(kind, r); }
static void n_result(void *env, void *cls, i32 r) { (void)env; (void)cls; ads_got_result(r); }
static void n_banner(void *env, void *cls, i32 height) { (void)env; (void)cls; ads_got_strip(height); }
static void n_privacy(void *env, void *cls, i32 needed) { (void)env; (void)cls; ads_got_choices(needed); }

/* ---------------------------------------------------------------- ads.c asks (the game's thread) */
void adnet_open(const char *setup) {
    void *env = java();
    Activity *a = tough_android_activity;
    if (!env || JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { ads_got_state(-1); return; }   /* PushLocalFrame */
    void *get = method(env, a->object, "getClassLoader", "()Ljava/lang/ClassLoader;");
    void *loader = get ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, a->object, get, 0) : 0;   /* CallObjectMethodA */
    if (failed(env)) loader = 0;
    void *load = loader ? method(env, loader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : 0;
    JValue v[2];
    mem_set(v, 0, sizeof v);
    v[0].l = load ? string(env, "org.tough.ToughAds") : 0;
    void *cls = v[0].l ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, loader, load, v) : 0;
    if (failed(env)) cls = 0;
    static const struct { const char *name, *sig; void *fn; } natives[] = {
        {"state", "(I)V", (void *)n_state},
        {"ready", "(II)V", (void *)n_ready},
        {"result", "(I)V", (void *)n_result},
        {"banner", "(I)V", (void *)n_banner},
        {"privacy", "(I)V", (void *)n_privacy},
    };
    if (cls && JNI(env, 215, i32 (*)(void *, void *, const void *, i32))(env, cls, natives, 5) != 0) {   /* RegisterNatives */
        failed(env);
        cls = 0;
    }
    void *start = cls ? static_method(env, cls, "start", "(Landroid/app/Activity;Ljava/lang/String;)V") : 0;
    call_show = start ? static_method(env, cls, "show", "(Landroid/app/Activity;I)V") : 0;
    call_place = call_show ? static_method(env, cls, "place", "(I)V") : 0;
    call_choices = call_place ? static_method(env, cls, "choices", "(Landroid/app/Activity;)V") : 0;
    if (call_choices) {
        ads_class = JNI(env, 21, void *(*)(void *, void *))(env, cls);                          /* NewGlobalRef */
        v[0].l = a->object;
        v[1].l = string(env, setup);
        call_static(env, start, v);
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    if (!ads_class) ads_got_state(-1);
}

void adnet_show(int kind) {
    void *env = java();
    if (!env || !ads_class) { ads_got_result(ADS_FAILED); return; }
    JValue v[2];
    mem_set(v, 0, sizeof v);
    v[0].l = tough_android_activity->object;         /* the activity of now: a second one may have taken over */
    v[1].i = kind;
    call_static(env, call_show, v);
}

void adnet_strip(int where) {
    void *env = java();
    if (!env || !ads_class) return;
    JValue v[1];
    mem_set(v, 0, sizeof v);
    v[0].i = where;
    call_static(env, call_place, v);
}

void adnet_choices(void) {
    void *env = java();
    if (!env || !ads_class) return;
    JValue v[1];
    mem_set(v, 0, sizeof v);
    v[0].l = tough_android_activity->object;
    call_static(env, call_choices, v);
}

void adnet_poll(void) {}
