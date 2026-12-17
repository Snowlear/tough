/*
 * Tough text input on Android: the system's own keyboard. A NativeActivity gets key events, but not what a soft
 * keyboard composes (suggestions, accents, every language's letters), so the field is Java's: org.tough.ToughText
 * (engine/android/ToughText.java) shows a small dialog with a text field over the game, which brings up the
 * keyboard, and tells us its text as it changes and how it ended. build_android.sh compiles that class only into a
 * game that calls text_input_begin.
 * As with the store: the class is the app's own, found through the activity's class loader; its native methods
 * are given to it here (RegisterNatives) and called on Java's main thread.
 */
#include "tough.h"

typedef union { i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])
typedef struct { void *callbacks, *vm, *env, *object; } Activity;           /* the start of ANativeActivity */
extern Activity *tough_android_activity;                                     /* platform_android.c */

static void *text_class, *call_show, *call_hide;

static void *java(void) {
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

/* ---------------------------------------------------------------- Java's calls (its main thread) */
static void n_changed(void *env, void *cls, void *js) {
    (void)cls;
    const char *s = js ? JNI(env, 169, const char *(*)(void *, void *, u8 *))(env, js, 0) : 0;   /* GetStringUTFChars */
    if (!s) return;
    text_input_set(s);
    JNI(env, 170, void (*)(void *, void *, const char *))(env, js, s);                      /* ReleaseStringUTFChars */
}
static void n_finished(void *env, void *cls, i32 state) { (void)env; (void)cls; text_input_finish(state); }

static int prepare(void *env) {
    if (text_class) return 1;
    Activity *a = tough_android_activity;
    void *get = method(env, a->object, "getClassLoader", "()Ljava/lang/ClassLoader;");
    void *loader = get ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, a->object, get, 0) : 0;   /* CallObjectMethodA */
    if (failed(env)) loader = 0;
    void *load = loader ? method(env, loader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : 0;
    JValue v[1];
    v[0].j = 0;
    v[0].l = load ? string(env, "org.tough.ToughText") : 0;
    void *cls = v[0].l ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, loader, load, v) : 0;
    if (failed(env)) cls = 0;
    static const struct { const char *name, *sig; void *fn; } natives[] = {
        {"changed", "(Ljava/lang/String;)V", (void *)n_changed},
        {"finished", "(I)V", (void *)n_finished},
    };
    if (cls && JNI(env, 215, i32 (*)(void *, void *, const void *, i32))(env, cls, natives, 2) != 0) { failed(env); cls = 0; }   /* RegisterNatives */
    call_show = cls ? static_method(env, cls, "show", "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;ILjava/lang/String;)V") : 0;
    call_hide = call_show ? static_method(env, cls, "hide", "()V") : 0;
    if (call_hide) text_class = JNI(env, 21, void *(*)(void *, void *))(env, cls);           /* NewGlobalRef */
    return text_class != 0;
}

int text_input_begin(const char *title, const char *initial, int max_letters) {
    return text_input_begin_choices(title, initial, max_letters, 0);
}

int text_input_begin_choices(const char *title, const char *initial, int max_letters, const char *choices) {
    text_input_start(initial, max_letters);
    void *env = java();
    if (!env || JNI(env, 19, i32 (*)(void *, i32))(env, 8) != 0) return 1;                  /* PushLocalFrame */
    if (prepare(env)) {
        JValue v[5];
        mem_set(v, 0, sizeof v);
        v[0].l = tough_android_activity->object;
        v[1].l = string(env, title ? title : "");
        v[2].l = string(env, initial ? initial : "");
        v[3].i = max_letters;
        v[4].l = string(env, choices ? choices : "");
        JNI(env, 143, void (*)(void *, void *, void *, const JValue *))(env, text_class, call_show, v);   /* CallStaticVoidMethodA */
        failed(env);
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    return 1;
}

void text_input_end(void) {
    tough_ti_open = 0;
    void *env = java();
    if (!env || !text_class) return;
    JNI(env, 143, void (*)(void *, void *, void *, const JValue *))(env, text_class, call_hide, 0);
    failed(env);
}
