/*
 * Tough platform layer: Android (ARM64, 32-bit ARM and x86-64), as a NativeActivity: the system's own activity loads
 * this library and calls ANativeActivity_onCreate; there is no SDK header, and no Java of ours but the empty
 * subclass build_android.sh gives the manifest (org.tough.ToughActivity, for Google Play's automatic protection).
 * The program links only what every Android has: libc (bionic, the system's interface, as libSystem is on
 * a Mac) and libandroid (the window, the input queue, the files packed in the APK). Sound is AAudio, loaded
 * at run time. The few things only Java can do (hiding the system's bars, asking where the screen's notch
 * is) are called through the JNI table by hand, the way the Direct3D back end calls COM tables.
 *
 * The activity's callbacks arrive on the system's main thread; the game runs on a thread of its own. It
 * draws on the phone's GPU (gpu_gles.c: OpenGL ES 3.0 through EGL, both loaded at run time), and where there
 * is none to be had, with the CPU renderer straight into the window's buffer. Either way each game pixel is a
 * whole number of screen pixels, and the frame is kept clear of the notch (unless the game asks for all of the
 * window: tough_under_cutout): what is left over round it stays black. EGL is the game thread's alone: the main thread only says that the window came or went, and the
 * game's thread makes or drops its surface at its next look (see "the window and the GPU" below).
 * When the program is put aside (home, a call) the game thread waits, the sound pauses, and the game is
 * told once it is back (tough_interrupted). When the activity is destroyed the process ends.
 * On a television (tough_tv) there are no fingers: the remote and a gamepad come as keys.
 */
#include "tough.h"

/* ---------------------------------------------------------------- the system: bionic's libc */
/* The system's own sizes: its size_t, ssize_t, off_t and time_t are a machine word, 32 bits on a phone that
 * runs a 32-bit Android (many cheap ones do, on a 64-bit chip) and 64 elsewhere: C's long is exactly that
 * there. The engine's usize is always 64 bits and must not stand in for them in these declarations. */
typedef unsigned long sys_size;
int   open(const char *path, int flags, ...);
long  read(int fd, void *buf, sys_size n);
long  write(int fd, const void *buf, sys_size n);
int   close(int fd);
int  *__errno(void);
int   mkstemp(char *name);
int   fsync(int fd);
int   rename(const char *from, const char *to);
int   link(const char *from, const char *to);
int   unlink(const char *path);
long  lseek(int fd, long off, int whence);
int   mkdir(const char *path, u32 mode);
void *mmap(void *addr, sys_size len, int prot, int flags, int fd, long off);
int   munmap(void *addr, sys_size len);
int   clock_gettime(int clock, long *ts);
int   nanosleep(const long *req, long *rem);
long  syscall(long number, ...);
long  sysconf(int name);
int   getpagesize(void);
void  _exit(int code) __attribute__((noreturn));
void *dlopen(const char *name, int flags);
void *dlsym(void *lib, const char *name);
int   pthread_attr_init(void *attr);
int   pthread_attr_setstacksize(void *attr, sys_size size);
int   pthread_attr_setdetachstate(void *attr, int state);
int   pthread_create(long *thread, const void *attr, void *(*fn)(void *), void *arg);

enum { O_RDONLY = 0, O_WRONLY = 1, O_CREAT = 0x40, O_TRUNC = 0x200, O_CLOEXEC = 0x80000 };
#if defined(__aarch64__)
enum { SYS_futex = 98 };
#elif defined(__x86_64__)
enum { SYS_futex = 202 };
#elif defined(__arm__)
enum { SYS_futex = 240 };
#else
#error "platform_android.c: unsupported CPU (ARM, 64-bit or 32-bit, and 64-bit x86 only)"
#endif

/* ---------------------------------------------------------------- the system: libandroid */
typedef struct Activity Activity;
typedef struct {
    void  (*on_start)(Activity *);
    void  (*on_resume)(Activity *);
    void *(*on_save_state)(Activity *, sys_size *size);
    void  (*on_pause)(Activity *);
    void  (*on_stop)(Activity *);
    void  (*on_destroy)(Activity *);
    void  (*on_focus)(Activity *, int has);
    void  (*on_window_created)(Activity *, void *window);
    void  (*on_window_resized)(Activity *, void *window);
    void  (*on_window_redraw)(Activity *, void *window);
    void  (*on_window_destroyed)(Activity *, void *window);
    void  (*on_input_created)(Activity *, void *queue);
    void  (*on_input_destroyed)(Activity *, void *queue);
    void  (*on_content_rect)(Activity *, const void *rect);
    void  (*on_config)(Activity *);
    void  (*on_low_memory)(Activity *);
} Callbacks;
struct Activity {                                    /* ANativeActivity */
    Callbacks *callbacks;
    void *vm, *env, *object;                         /* Java's machine, the main thread's JNI table, the activity */
    const char *data_path, *external_path;           /* the program's own folder for its files */
    i32 sdk;
    void *instance, *assets;
    const char *obb_path;
};
typedef struct { i32 w, h, stride, format; void *bits; u32 reserved[6]; } WindowBuffer;

void ANativeActivity_finish(Activity *a);
void ANativeActivity_setWindowFlags(Activity *a, u32 add, u32 remove);
void ANativeWindow_acquire(void *w);
void ANativeWindow_release(void *w);
i32  ANativeWindow_getWidth(void *w);
i32  ANativeWindow_getHeight(void *w);
i32  ANativeWindow_setBuffersGeometry(void *w, i32 width, i32 height, i32 format);
i32  ANativeWindow_lock(void *w, WindowBuffer *out, void *dirty);
i32  ANativeWindow_unlockAndPost(void *w);
i32  AInputQueue_getEvent(void *q, void **event);
i32  AInputQueue_preDispatchEvent(void *q, void *event);
void AInputQueue_finishEvent(void *q, void *event, int handled);
i32  AInputEvent_getType(const void *e);
i32  AInputEvent_getSource(const void *e);
i32  AKeyEvent_getAction(const void *e);
i32  AKeyEvent_getKeyCode(const void *e);
i32  AKeyEvent_getRepeatCount(const void *e);
i32  AMotionEvent_getAction(const void *e);
i64  AMotionEvent_getEventTime(const void *e);          /* nanoseconds, CLOCK_MONOTONIC */
sys_size AMotionEvent_getPointerCount(const void *e);
i32  AMotionEvent_getPointerId(const void *e, sys_size i);
f32  AMotionEvent_getX(const void *e, sys_size i);
f32  AMotionEvent_getY(const void *e, sys_size i);
sys_size AMotionEvent_getHistorySize(const void *e);
f32  AMotionEvent_getHistoricalX(const void *e, sys_size i, sys_size h);
f32  AMotionEvent_getHistoricalY(const void *e, sys_size i, sys_size h);
f32  AMotionEvent_getAxisValue(const void *e, i32 axis, sys_size i);
void *AAssetManager_open(void *mgr, const char *name, int mode);
i64  AAsset_getLength64(void *asset);
int  AAsset_read(void *asset, void *buf, sys_size n);
void AAsset_close(void *asset);
void *AConfiguration_new(void);
void AConfiguration_fromAssetManager(void *config, void *mgr);
void AConfiguration_getLanguage(void *config, char *out2);
void AConfiguration_getCountry(void *config, char *out2);
i32  AConfiguration_getUiModeType(void *config);
i32  AConfiguration_getDensity(void *config);
void AConfiguration_delete(void *config);

/* ---------------------------------------------------------------- what the two threads share */
Activity *tough_android_activity;                    /* not static: the store (store_play.c) calls Java itself */
#define activity tough_android_activity
static volatile i32 gate;                            /* a lock round the window and the input queue */
static void *window, *queue;                         /* the main thread sets them, the game thread uses them: both under `gate` */
/* The window and the GPU. A window is held (ANativeWindow_acquire) from the moment it is given until whoever
 * holds it lets go: the main thread when it is taken back, unless the game's thread has made an EGL surface
 * on it (window_taken) - then that thread, once it has dropped the surface. So the window outlives every
 * use of it, whichever thread is slow. window_gen counts the comings and goings; surf_gen is the count the
 * game's thread has acted on. Both under `gate`; the main thread also reads surf_gen as it waits. */
static volatile i32 window_gen, surf_gen;
static int window_taken;
static void *surf_window;                            /* the game thread's: the window its EGL surface is on */
static volatile i32 resumed, focused;
static volatile i32 density_dirty = 1;
static volatile i32 text_dirty = 1;
static volatile i32 locale_dirty = 1;
static volatile i32 inset_l, inset_t, inset_r, inset_b;   /* the notch's share of each side of the window, screen pixels */

void plat_wait(volatile i32 *addr, i32 seen) { syscall(SYS_futex, addr, 128, seen, 0L, 0L, 0L); }   /* WAIT_PRIVATE */
void plat_wake_all(volatile i32 *addr) { syscall(SYS_futex, addr, 129, 0x7FFFFFFF, 0L, 0L, 0L); }   /* WAKE_PRIVATE */

/* 0 free, 1 held, 2 held and someone waits */
static void gate_in(void) {
    i32 c = 0;
    if (__atomic_compare_exchange_n(&gate, &c, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(&gate, 2, __ATOMIC_ACQUIRE) != 0) plat_wait(&gate, 2);
}
static void gate_out(void) {
    if (__atomic_exchange_n(&gate, 0, __ATOMIC_RELEASE) == 2) plat_wake_all(&gate);
}

/* ---------------------------------------------------------------- Java, by its table (main thread only)
 * A JNIEnv is a pointer to a table of functions; the numbers are their places in it, fixed since Java 1.2. */
typedef union { i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])

static int j_failed(void *env) {                     /* an exception: put it out, and say so */
    if (!JNI(env, 228, u8 (*)(void *))(env)) return 0;                              /* ExceptionCheck */
    JNI(env, 17, void (*)(void *))(env);                                            /* ExceptionClear */
    return 1;
}
static void *j_method(void *env, void *obj, const char *name, const char *sig) {
    void *cls = JNI(env, 31, void *(*)(void *, void *))(env, obj);                  /* GetObjectClass */
    void *m = cls ? JNI(env, 33, void *(*)(void *, void *, const char *, const char *))(env, cls, name, sig) : 0;   /* GetMethodID */
    return j_failed(env) ? 0 : m;
}
static void *j_object(void *env, void *obj, const char *name, const char *sig) {
    void *m = obj ? j_method(env, obj, name, sig) : 0;
    if (!m) return 0;
    void *r = JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, obj, m, 0);   /* CallObjectMethodA */
    return j_failed(env) ? 0 : r;
}
static int j_int(void *env, void *obj, const char *name) {
    void *m = obj ? j_method(env, obj, name, "()I") : 0;
    if (!m) return 0;
    int r = JNI(env, 51, i32 (*)(void *, void *, void *, const JValue *))(env, obj, m, 0);       /* CallIntMethodA */
    return j_failed(env) ? 0 : r;
}
static void j_set_int(void *env, void *obj, const char *name, int v) {
    void *m = obj ? j_method(env, obj, name, "(I)V") : 0;
    if (!m) return;
    JValue a;
    a.j = 0;
    a.i = v;
    JNI(env, 63, void (*)(void *, void *, void *, const JValue *))(env, obj, m, &a);             /* CallVoidMethodA */
    j_failed(env);
}

/* the whole screen is the game's: the system's bars hidden (they slide back in over it for a moment on a
 * swipe from the edge). And where the notch is: Android 15 and later lay the window out under it. */
static void screen_setup(Activity *a) {
    void *env = a->env;
    void *win = j_object(env, a->object, "getWindow", "()Landroid/view/Window;");
    void *decor = j_object(env, win, "getDecorView", "()Landroid/view/View;");
    if (!decor) return;
    /* LAYOUT_STABLE | LAYOUT_HIDE_NAVIGATION | LAYOUT_FULLSCREEN | HIDE_NAVIGATION | FULLSCREEN | IMMERSIVE_STICKY */
    j_set_int(env, decor, "setSystemUiVisibility", 0x100 | 0x200 | 0x400 | 0x2 | 0x4 | 0x1000);
    void *insets = j_object(env, decor, "getRootWindowInsets", "()Landroid/view/WindowInsets;");
    void *cut = insets && a->sdk >= 28 ? j_object(env, insets, "getDisplayCutout", "()Landroid/view/DisplayCutout;") : 0;
    if (!insets) return;                                                    /* not on the screen yet: keep what we know */
    __atomic_store_n(&inset_l, cut ? j_int(env, cut, "getSafeInsetLeft") : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&inset_t, cut ? j_int(env, cut, "getSafeInsetTop") : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&inset_r, cut ? j_int(env, cut, "getSafeInsetRight") : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&inset_b, cut ? j_int(env, cut, "getSafeInsetBottom") : 0, __ATOMIC_RELEASE);
}

/* ---------------------------------------------------------------- the activity's callbacks (main thread) */
/* Under gate, the game thread's request and the main thread's changes reach the window in order.
 * KEEP_SCREEN_ON only holds a lit screen. Never ask Android to turn it on. */
static int awake_requested, awake_set;
static void sync_awake(void) {
    int on = awake_requested && __atomic_load_n(&resumed, __ATOMIC_ACQUIRE) && __atomic_load_n(&focused, __ATOMIC_ACQUIRE);
    if (!activity || on == awake_set) return;
    ANativeActivity_setWindowFlags(activity, on ? 0x80 : 0, on ? 0 : 0x80);
    awake_set = on;
}
static void foreground_state(Activity *a, volatile i32 *state, int value) {
    gate_in();
    if (a == activity) {
        __atomic_store_n(state, value, __ATOMIC_RELEASE);
        sync_awake();
    }
    gate_out();
}
static void on_resume(Activity *a) {
    __atomic_store_n(&text_dirty, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&locale_dirty, 1, __ATOMIC_RELEASE);
    foreground_state(a, &resumed, 1);
    screen_setup(a);
}
static void on_pause(Activity *a) { foreground_state(a, &resumed, 0); }
static void on_focus(Activity *a, int has) {
    foreground_state(a, &focused, has);
    if (has) screen_setup(a);                                               /* the bars come back with a dialog or the keyboard */
}
static void window_let_go(void) {                                           /* under `gate`: the window is no longer ours to hand out */
    if (!window) return;
    if (!window_taken) ANativeWindow_release(window);                       /* else the game's thread does, after its surface */
    window = 0;
    window_taken = 0;
    window_gen++;
}
static void on_window_created(Activity *a, void *w) {
    gate_in();
    window_let_go();                                                        /* (never seen: a second one before the first went) */
    ANativeWindow_acquire(w);
    window = w;
    window_gen++;
    if (!tough_gpu_ready) ANativeWindow_setBuffersGeometry(w, 0, 0, 2);     /* the CPU's way: the window's own size, RGBX 8888 */
    gate_out();
    screen_setup(a);
}
/* Once we return the system takes the window's buffers away. The CPU's way is out of it at once: it draws
 * under `gate`. The GPU's surface is dropped by the game's thread at its next look, a frame or 20 ms away,
 * and we wait for that - but not for ever: a game deep in a long step must not hold the system's thread,
 * and what it draws meanwhile goes to a window that is still held, and simply fails. */
static void on_window_destroyed(Activity *a, void *w) {
    (void)a; (void)w;
    gate_in();
    window_let_go();
    i32 gen = window_gen;
    gate_out();
    for (int i = 0; tough_gpu_ready && i < 200 && __atomic_load_n(&surf_gen, __ATOMIC_ACQUIRE) != gen; i++) plat_sleep_ms(2);
}
static void on_window_changed(Activity *a, void *w) { (void)w; screen_setup(a); }
static void on_content_rect(Activity *a, const void *rect) { (void)rect; screen_setup(a); }
static void on_config(Activity *a) {
    __atomic_store_n(&density_dirty, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&text_dirty, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&locale_dirty, 1, __ATOMIC_RELEASE);
    screen_setup(a);
}
static void on_input_created(Activity *a, void *q) { (void)a; gate_in(); queue = q; gate_out(); }
static void on_input_destroyed(Activity *a, void *q) { (void)a; (void)q; gate_in(); queue = 0; gate_out(); }
static void *on_save_state(Activity *a, sys_size *size) { (void)a; *size = 0; return 0; }
static void on_nothing(Activity *a) { (void)a; }
/* The engine's state is the process's: a new activity gets a new process. The game has saved what it keeps. */
static void on_destroy(Activity *a) { (void)a; _exit(0); }

/* ---------------------------------------------------------------- a buzz (the game's thread)
 * The motor is Java's. The game's thread joins Java's machine the first time, and keeps the Vibrator and
 * the class that describes a buzz; after that a buzz is two calls. The manifest must ask for VIBRATE
 * (build_android.sh --vibrate): without it Java throws, the exception is put out, and nothing happens. */
static void *vib_env, *vib_obj, *vib_class, *vib_make, *vib_play;
static int vib_state;                                /* 0 not tried yet, 1 ready, -1 there is none */

static void vib_setup(void) {
    void *env = 0;
    vib_state = -1;
    if (JNI(activity->vm, 4, i32 (*)(void *, void **, void *))(activity->vm, &env, 0) != 0 || !env) return;   /* AttachCurrentThread */
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { j_failed(env); return; }                           /* PushLocalFrame */
    JValue a;
    a.j = 0;
    a.l = JNI(env, 167, void *(*)(void *, const char *))(env, "vibrator");                                    /* NewStringUTF */
    if (j_failed(env)) a.l = 0;
    void *get = a.l ? j_method(env, activity->object, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;") : 0;
    void *v = get ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, activity->object, get, &a) : 0;
    if (j_failed(env)) v = 0;
    void *cls = v ? JNI(env, 6, void *(*)(void *, const char *))(env, "android/os/VibrationEffect") : 0;      /* FindClass */
    if (j_failed(env)) cls = 0;
    void *make = cls ? JNI(env, 113, void *(*)(void *, void *, const char *, const char *))                   /* GetStaticMethodID */
                           (env, cls, "createOneShot", "(JI)Landroid/os/VibrationEffect;") : 0;
    if (j_failed(env)) make = 0;
    void *play = make ? j_method(env, v, "vibrate", "(Landroid/os/VibrationEffect;)V") : 0;
    if (play) {                                                             /* kept past this call: global references */
        vib_obj = JNI(env, 21, void *(*)(void *, void *))(env, v);                                            /* NewGlobalRef */
        vib_class = JNI(env, 21, void *(*)(void *, void *))(env, cls);
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                                          /* PopLocalFrame */
    if (!vib_obj || !vib_class) return;
    vib_env = env;
    vib_make = make;
    vib_play = play;
    vib_state = 1;
}

/* new Intent(ACTION_VIEW, Uri.parse(url)), in a task of its own, started by the activity; 0 when no app takes it */
int plat_open_url(const char *url) {
    void *env = 0;
    if (!url || !activity || JNI(activity->vm, 4, i32 (*)(void *, void **, void *))(activity->vm, &env, 0) != 0 || !env) return 0;
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { j_failed(env); return 0; }                         /* PushLocalFrame */
    int ok = 0;
    void *uri_c = JNI(env, 6, void *(*)(void *, const char *))(env, "android/net/Uri");                       /* FindClass */
    void *int_c = j_failed(env) ? 0 : JNI(env, 6, void *(*)(void *, const char *))(env, "android/content/Intent");
    if (j_failed(env)) int_c = 0;
    void *parse = uri_c && int_c ? JNI(env, 113, void *(*)(void *, void *, const char *, const char *))       /* GetStaticMethodID */
                                       (env, uri_c, "parse", "(Ljava/lang/String;)Landroid/net/Uri;") : 0;
    void *make = parse && !j_failed(env) ? JNI(env, 33, void *(*)(void *, void *, const char *, const char *))   /* GetMethodID */
                                               (env, int_c, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V") : 0;
    if (j_failed(env)) make = 0;
    JValue a[2];
    a[0].j = a[1].j = 0;
    a[0].l = make ? JNI(env, 167, void *(*)(void *, const char *))(env, url) : 0;                            /* NewStringUTF */
    void *uri = a[0].l && !j_failed(env) ? JNI(env, 116, void *(*)(void *, void *, void *, const JValue *))(env, uri_c, parse, a) : 0;   /* CallStaticObjectMethodA */
    if (j_failed(env)) uri = 0;
    a[0].l = uri ? JNI(env, 167, void *(*)(void *, const char *))(env, "android.intent.action.VIEW") : 0;
    a[1].l = uri;
    void *in = a[0].l && !j_failed(env) ? JNI(env, 30, void *(*)(void *, void *, void *, const JValue *))(env, int_c, make, a) : 0;   /* NewObjectA */
    if (j_failed(env)) in = 0;
    if (in) {
        void *flags = j_method(env, in, "addFlags", "(I)Landroid/content/Intent;");
        JValue f;
        f.j = 0;
        f.i = 0x10000000;                            /* FLAG_ACTIVITY_NEW_TASK */
        if (flags) { JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, in, flags, &f); j_failed(env); }
        void *start = j_method(env, activity->object, "startActivity", "(Landroid/content/Intent;)V");
        JValue s;
        s.j = 0;
        s.l = in;
        if (start) {
            JNI(env, 63, void (*)(void *, void *, void *, const JValue *))(env, activity->object, start, &s);   /* CallVoidMethodA */
            ok = !j_failed(env);                     /* ActivityNotFoundException: no app takes it */
        }
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                                          /* PopLocalFrame */
    return ok;
}

void plat_keep_awake(int on) {
#ifdef TOUGH_QA_TIMEOUT_SECONDS
    (void)on;                                                               /* timed tests never hold the screen */
#else
    gate_in();
    awake_requested = on != 0;
    sync_awake();
    gate_out();
#endif
}
/* FLAG_SECURE: what is on the screen stays out of the system's pictures of it and off displays that are not secure */
void plat_private_screen(int on) { if (activity) ANativeActivity_setWindowFlags(activity, on ? 0x2000 : 0, on ? 0 : 0x2000); }
void plat_vibrate(int ms, int strength) {
    if (ms <= 0 || tough_tv) return;
    if (!vib_state) vib_setup();
    if (vib_state < 0) return;
    void *env = vib_env;
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 4) != 0) { j_failed(env); return; }                           /* PushLocalFrame */
    JValue a[2], b;
    a[0].j = ms > 2000 ? 2000 : ms;
    a[1].j = 0;
    a[1].i = strength < 1 ? 1 : strength > 255 ? 255 : strength;
    b.j = 0;
    b.l = JNI(env, 116, void *(*)(void *, void *, void *, const JValue *))(env, vib_class, vib_make, a);      /* CallStaticObjectMethodA */
    if (!j_failed(env) && b.l) {
        JNI(env, 63, void (*)(void *, void *, void *, const JValue *))(env, vib_obj, vib_play, &b);           /* CallVoidMethodA */
        j_failed(env);
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                                          /* PopLocalFrame */
}

/* ---------------------------------------------------------------- memory, time, files */
void tough_crash_note(const char *s) { (void)s; }      /* a crash record: Windows only, so far */
void plat_exit(int code) { _exit(code); }
/* An app has no command line; for trying things on a phone, the activity's start can carry one as an extra:
 *   adb shell am start -n <app id>/android.app.NativeActivity --es args "--demo=kit --fps=60"
 * Read once, from the game's thread (it joins Java's machine as the vibrator does). */
static char app_args[512];
static int app_args_read;
static const char *args_text(void) {
    if (app_args_read || !activity) return app_args;
    app_args_read = 1;
    void *env = 0;
    if (JNI(activity->vm, 4, i32 (*)(void *, void **, void *))(activity->vm, &env, 0) != 0 || !env) return app_args;   /* AttachCurrentThread */
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 8) != 0) { j_failed(env); return app_args; }                    /* PushLocalFrame */
    void *intent = j_object(env, activity->object, "getIntent", "()Landroid/content/Intent;");
    void *get = intent ? j_method(env, intent, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;") : 0;
    JValue a;
    a.j = 0;
    a.l = get ? JNI(env, 167, void *(*)(void *, const char *))(env, "args") : 0;                              /* NewStringUTF */
    void *str = a.l && !j_failed(env) ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, intent, get, &a) : 0;
    if (j_failed(env)) str = 0;
    const char *utf = str ? JNI(env, 169, const char *(*)(void *, void *, u8 *))(env, str, 0) : 0;            /* GetStringUTFChars */
    if (utf) {
        usize n = str_len(utf);
        if (n > sizeof app_args - 1) n = sizeof app_args - 1;
        mem_copy(app_args, utf, n);
        app_args[n] = 0;
        JNI(env, 170, void (*)(void *, void *, const char *))(env, str, utf);                                 /* ReleaseStringUTFChars */
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                                          /* PopLocalFrame */
    return app_args;
}
int plat_has_arg(const char *flag) { return str_find(args_text(), flag) >= 0; }
const char *plat_arg(const char *prefix) {
    const char *t = args_text();
    int i = str_find(t, prefix);
    return i < 0 ? 0 : t + i + str_len(prefix);
}

void *plat_alloc(usize size) {
    void *p = mmap(0, size, 3, 0x22, -1, 0);                                /* RW, PRIVATE | ANONYMOUS */
    return p == (void *)-1 ? 0 : p;
}
void plat_free(void *p, usize size) { if (p) munmap(p, size); }

i64 plat_now_us(void) {
    long ts[2];
    clock_gettime(1, ts);                                                   /* CLOCK_MONOTONIC */
    return (i64)ts[0] * 1000000 + ts[1] / 1000;
}
i64 plat_utc_seconds(void) {
    long ts[2] = {0, 0};
    clock_gettime(0, ts);                                                   /* CLOCK_REALTIME */
    return ts[0];
}
void plat_sleep_ms(int ms) {
    long ts[2] = {ms / 1000, (long)(ms % 1000) * 1000000};
    nanosleep(ts, 0);
}

/* Only query the configuration if a game asks for density. Android reserves
 * 0, 0xfffe and 0xffff for default, any and no density. */
int plat_density_dpi(void) {
    static int dpi;
    if (__atomic_load_n(&density_dirty, __ATOMIC_ACQUIRE)) {
        __atomic_exchange_n(&density_dirty, 0, __ATOMIC_ACQ_REL);
        void *c = AConfiguration_new();
        if (!c) return dpi;
        AConfiguration_fromAssetManager(c, activity->assets);
        int d = AConfiguration_getDensity(c);
        dpi = d > 0 && d < 0xfffe ? d : 0;
        AConfiguration_delete(c);
    }
    return dpi;
}
/* "pt-BR", "zh-TW": the language and the country the phone is set to ("en" alone if there is no country) */
static const char *asset_locale(void) {
    static char code[8];
    if (!activity) return 0;
    void *c = AConfiguration_new();
    if (!c) return 0;
    AConfiguration_fromAssetManager(c, activity->assets);
    char l[3] = {0}, r[3] = {0};
    AConfiguration_getLanguage(c, l);
    AConfiguration_getCountry(c, r);
    AConfiguration_delete(c);
    if (!(l[0] >= 'a' && l[0] <= 'z' && l[1] >= 'a' && l[1] <= 'z')) return 0;
    code[0] = l[0]; code[1] = l[1]; code[2] = 0;
    if (r[0] >= 'A' && r[0] <= 'Z' && r[1] >= 'A' && r[1] <= 'Z') { code[2] = '-'; code[3] = r[0]; code[4] = r[1]; code[5] = 0; }
    return code;
}
const char *plat_locale(void) {
    const char *code = asset_locale();
    return code ? code : "en";
}

/* The NDK's two-byte fields cannot carry a script or a three-letter language.
 * Ask the activity's resources on demand, using this thread's own JNI table. */
static const char *resource_locale(void) {
    static char tag[128];
    void *env = 0;
    if (!activity || activity->sdk < 24 || !activity->vm ||
        JNI(activity->vm, 4, i32 (*)(void *, void **, void *))(activity->vm, &env, 0) != 0 || !env)
        return 0;
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { j_failed(env); return 0; }
    void *res = j_object(env, activity->object, "getResources", "()Landroid/content/res/Resources;");
    void *cfg = j_object(env, res, "getConfiguration", "()Landroid/content/res/Configuration;");
    void *list = j_object(env, cfg, "getLocales", "()Landroid/os/LocaleList;");
    void *get = list ? j_method(env, list, "get", "(I)Ljava/util/Locale;") : 0;
    JValue first = {0};
    void *loc = get ? JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, list, get, &first) : 0;
    if (j_failed(env)) loc = 0;
    void *str = j_object(env, loc, "toLanguageTag", "()Ljava/lang/String;");
    const char *utf = str ? JNI(env, 169, const char *(*)(void *, void *, u8 *))(env, str, 0) : 0;
    usize n = 0;
    if (utf) {
        while (utf[n] && n < sizeof tag - 1) { tag[n] = utf[n]; n++; }
        if (utf[n]) { while (n && tag[n-1] != '-') n--; if (n) n--; }
        tag[n] = 0;
        JNI(env, 170, void (*)(void *, void *, const char *))(env, str, utf);
    }
    j_failed(env);
    JNI(env, 20, void *(*)(void *, void *))(env, 0);
    return n >= 2 ? tag : 0;
}
const char *plat_locale_tag(void) {
    const char *tag = resource_locale();
    return tag ? tag : plat_locale();
}
/* Consume before reading so a configuration change during JNI stays pending.
 * A failed read must be distinguishable from a genuine switch to English. */
const char *plat_poll_locale(int force) {
    if (!activity || (!force && !__atomic_load_n(&locale_dirty, __ATOMIC_ACQUIRE))) return 0;
    __atomic_exchange_n(&locale_dirty, 0, __ATOMIC_ACQ_REL);
    return activity->sdk >= 24 ? resource_locale() : asset_locale();
}

/* A layout preference, never a multiplier for sp. Only the game thread reads
 * the cached value. Consume the flag before JNI so a new change is not lost. */
int plat_large_text(void) {
    static int large;
    if (!activity || !__atomic_load_n(&text_dirty, __ATOMIC_ACQUIRE)) return large;
    __atomic_exchange_n(&text_dirty, 0, __ATOMIC_ACQ_REL);
    void *env = 0;
    if (!activity->vm || JNI(activity->vm, 4, i32 (*)(void *, void **, void *))(activity->vm, &env, 0) != 0 || !env)
        return large;
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 8) != 0) { j_failed(env); return large; }
    void *res = j_object(env, activity->object, "getResources", "()Landroid/content/res/Resources;");
    void *cfg = j_object(env, res, "getConfiguration", "()Landroid/content/res/Configuration;");
    void *cls = cfg ? JNI(env, 31, void *(*)(void *, void *))(env, cfg) : 0;
    void *field = cls ? JNI(env, 94, void *(*)(void *, void *, const char *, const char *))(env, cls, "fontScale", "F") : 0;
    if (!j_failed(env) && field) {
        f32 value = JNI(env, 102, f32 (*)(void *, void *, void *))(env, cfg, field);
        if (!j_failed(env) && value > 0 && __builtin_isfinite(value)) large = value > 1.0f;
    }
    JNI(env, 20, void *(*)(void *, void *))(env, 0);
    return large;
}

const char *plat_language(void) {
    static char code[3];
    void *c = AConfiguration_new();
    if (!c) return "en";
    AConfiguration_fromAssetManager(c, activity->assets);
    AConfiguration_getLanguage(c, code);
    AConfiguration_delete(c);
    return code[0] >= 'a' && code[0] <= 'z' && code[1] >= 'a' && code[1] <= 'z' ? code : "en";
}

usize plat_memory(void) {                            /* resident pages, from /proc/self/statm */
    char b[128];
    int fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    i64 n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    const char *p = b;
    while (*p && *p != ' ') p++;
    return (usize)str_to_int(p + (*p == ' ')) * (usize)getpagesize();
}

/* "Next to the program" is the app's own folder for its files (/data/user/0/<id>/files): a save lives
 * there, and leaves with the app. The files the game came with are packed in the APK (its assets). */
static char data_dir[512];

const char *plat_beside_exe(const char *name) {
    static char full[1024];
    usize n = str_len(data_dir), k = str_len(name);
    if (n + k + 2 > sizeof full) k = 0;
    mem_copy(full, data_dir, n);
    full[n] = '/';
    mem_copy(full + n + 1, name, k);
    full[n + 1 + k] = 0;
    return full;
}

int plat_write_file(const char *path, const void *data, usize size) {
    if (path[0] != '/') path = plat_beside_exe(path);                       /* the working folder is "/": not ours to write */
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    i64 n = write(fd, data, size);
    close(fd);
    return n == (i64)size;
}

/* bionic exports renameat2 from API 30. Resolve it at runtime so the same binary
 * also loads on older releases. Never use a check followed by plain rename for a
 * new save: a file the game could not read or one created meanwhile must survive. */
typedef int (*RenameExclusive)(int, const char *, int, const char *, unsigned);
static int save_failure(const char *stage, int error, int exclusive_error) {
#ifdef TOUGH_SAVE_DIAGNOSTICS
    static int reported;
    if (!__atomic_exchange_n(&reported, 1, __ATOMIC_RELAXED)) {
        typedef int (*Log)(int, const char *, const char *, ...);
        void *lib = dlopen("liblog.so", 2);
        Log log = lib ? (Log)dlsym(lib, "__android_log_print") : 0;
        if (log) log(5, "ToughSave", "stage=%s errno=%d exclusive_errno=%d", stage, error, exclusive_error);
    }
#else
    (void)stage; (void)error; (void)exclusive_error;
#endif
    return 0;
}

int plat_write_file_atomic(const char *path, const void *data, usize size, int replace) {
    if (!path || !*path || (!data && size)) return save_failure("input", 0, 0);
    if (path[0] != '/') path = plat_beside_exe(path);
    char tmp[1024];
    usize n = str_len(path);
    if (!n || path[n - 1] == '/' || n + 12 > sizeof tmp || size > 0x7fffffff) return save_failure("path-size", 0, 0);
    mem_copy(tmp, path, n);
    mem_copy(tmp + n, ".tmp.XXXXXX", 12);
    int fd = mkstemp(tmp);                                                   /* private, in the same directory */
    if (fd < 0) return save_failure("create", *__errno(), 0);
    const char *stage = 0;
    int error = 0, exclusive_error = 0;
    for (usize done = 0; done < size;) {
        long w = write(fd, (const u8 *)data + done, (sys_size)(size - done));
        if (w > 0) { done += (usize)w; continue; }
        if (w < 0 && *__errno() == 4) continue;                             /* EINTR */
        stage = "write"; error = w < 0 ? *__errno() : 0; break;
    }
    while (!stage && fsync(fd) != 0) {
        if (*__errno() == 4) continue;
        stage = "sync"; error = *__errno();
    }
    if (close(fd) && !stage) { stage = "close"; error = *__errno(); }
    if (!stage && replace) {
        if (rename(tmp, path) == 0) return 1;
        stage = "replace"; error = *__errno();
    } else if (!stage) {
        void *all = sizeof(void *) == 8 ? 0 : (void *)-1;                   /* bionic RTLD_DEFAULT */
        RenameExclusive publish = (RenameExclusive)dlsym(all, "renameat2");
        if (publish) {
            if (publish(-100, tmp, -100, path, 1) == 0) return 1;           /* AT_FDCWD, RENAME_NOREPLACE */
            exclusive_error = *__errno();
        }
        if (exclusive_error == 17) { stage = "exists"; error = exclusive_error; } /* EEXIST */
        else if (link(tmp, path) != 0) { stage = "publish"; error = *__errno(); } /* older bionic/filesystems */
    }
    unlink(tmp);
    return stage ? save_failure(stage, error, exclusive_error) : 1;
}

static void *read_whole(const char *path, usize *size) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    i64 n = lseek(fd, 0, 2);                                                /* SEEK_END */
    lseek(fd, 0, 0);
    u8 *p = n >= 0 ? plat_alloc((usize)n + 1) : 0;
    i64 got = 0;
    while (p && got < n) {
        i64 r = read(fd, p + got, (usize)(n - got));
        if (r <= 0) break;
        got += r;
    }
    close(fd);
    if (p && got != n) { plat_free(p, (usize)n + 1); p = 0; }
    if (p && size) *size = (usize)n;
    return p;
}

static void *read_asset(const char *path, usize *size) {
    void *a = AAssetManager_open(activity->assets, path, 3);                /* AASSET_MODE_BUFFER */
    if (!a) return 0;
    i64 n = AAsset_getLength64(a), got = 0;
    u8 *p = n >= 0 ? plat_alloc((usize)n + 1) : 0;
    while (p && got < n) {
        int r = AAsset_read(a, p + got, (usize)(n - got));
        if (r <= 0) break;
        got += r;
    }
    AAsset_close(a);
    if (p && got != n) { plat_free(p, (usize)n + 1); p = 0; }
    if (p && size) *size = (usize)n;
    return p;
}

/* a relative path: among the app's own files first (what the game wrote), then in the APK */
void *plat_read_file(const char *path, usize *size) {
    if (path[0] == '/') return read_whole(path, size);
    void *p = read_whole(plat_beside_exe(path), size);
    return p ? p : read_asset(path, size);
}

/* ---------------------------------------------------------------- threads */
int plat_cpu_count(void) {
    long n = sysconf(0x61);                                                 /* _SC_NPROCESSORS_ONLN */
    return n > 0 ? (int)n : 1;
}

typedef struct { void (*fn)(void *); void *arg; } ThreadStart;
static void *thread_main(void *p) {
    ThreadStart s = *(ThreadStart *)p;
    plat_free(p, sizeof s);
    s.fn(s.arg);
    return 0;
}

/* bionic's own threads: the system's libraries we call expect its thread state */
int plat_thread_start(void (*fn)(void *), void *arg, usize stack_size) {
    u64 attr[16];                                                           /* a pthread_attr_t is 56 bytes */
    long t;
    ThreadStart *s = plat_alloc(sizeof *s);
    if (!s || pthread_attr_init(attr) != 0) return 0;
    s->fn = fn;
    s->arg = arg;
    pthread_attr_setstacksize(attr, stack_size ? stack_size : 1 << 20);
    pthread_attr_setdetachstate(attr, 1);                                   /* detached */
    return pthread_create(&t, attr, thread_main, s) == 0;
}

/* ---------------------------------------------------------------- sound: AAudio, loaded at run time */
static i32 (*aa_builder_new)(void **builder);
static void (*aa_set_rate)(void *b, i32 rate), (*aa_set_channels)(void *b, i32 n), (*aa_set_format)(void *b, i32 f),
            (*aa_set_mode)(void *b, i32 m), (*aa_set_usage)(void *b, i32 u),
            (*aa_set_data)(void *b, i32 (*cb)(void *, void *, void *, i32), void *user),
            (*aa_set_error)(void *b, void (*cb)(void *, void *, i32), void *user);
static i32 (*aa_open)(void *b, void **stream), (*aa_builder_delete)(void *b), (*aa_start)(void *s), (*aa_pause)(void *s),
           (*aa_stop)(void *s), (*aa_close)(void *s);
static void *aa_stream;
static void (*sound_fill)(i16 *out, int frames);
static int sound_rate;
static volatile i32 sound_lost;                      /* the device went away (headphones pulled out): open another */

static i32 sound_data(void *stream, void *user, void *out, i32 frames) {   /* on AAudio's own thread */
    (void)stream; (void)user;
    sound_fill(out, frames);
    return 0;                                                               /* go on */
}
static void sound_error(void *stream, void *user, i32 error) {
    (void)stream; (void)user; (void)error;
    __atomic_store_n(&sound_lost, 1, __ATOMIC_RELEASE);
}

static int sound_start(void) {
    void *b = 0;
    aa_stream = 0;
    if (aa_builder_new(&b) != 0 || !b) return 0;
    aa_set_rate(b, sound_rate);
    aa_set_channels(b, 2);
    aa_set_format(b, 1);                                                    /* 16-bit */
    aa_set_mode(b, 12);                                                     /* low latency */
    if (aa_set_usage) aa_set_usage(b, 14);                                  /* a game's sound (Android 9 on) */
    aa_set_data(b, sound_data, 0);
    aa_set_error(b, sound_error, 0);
    i32 r = aa_open(b, &aa_stream);
    aa_builder_delete(b);
    if (r != 0 || !aa_stream) { aa_stream = 0; return 0; }
    return aa_start(aa_stream) == 0;
}

#define AA(var, name) var = (__typeof__(var))dlsym(lib, name)
int plat_audio_open(int rate, int frames, void (*fill)(i16 *out, int frames)) {
    (void)frames;                                                           /* the device says how much it wants each time */
    void *lib = dlopen("libaaudio.so", 2);                                  /* RTLD_NOW */
    if (!lib) return 0;
    AA(aa_builder_new, "AAudio_createStreamBuilder");
    AA(aa_set_rate, "AAudioStreamBuilder_setSampleRate");
    AA(aa_set_channels, "AAudioStreamBuilder_setChannelCount");
    AA(aa_set_format, "AAudioStreamBuilder_setFormat");
    AA(aa_set_mode, "AAudioStreamBuilder_setPerformanceMode");
    AA(aa_set_usage, "AAudioStreamBuilder_setUsage");
    AA(aa_set_data, "AAudioStreamBuilder_setDataCallback");
    AA(aa_set_error, "AAudioStreamBuilder_setErrorCallback");
    AA(aa_open, "AAudioStreamBuilder_openStream");
    AA(aa_builder_delete, "AAudioStreamBuilder_delete");
    AA(aa_start, "AAudioStream_requestStart");
    AA(aa_pause, "AAudioStream_requestPause");
    AA(aa_stop, "AAudioStream_requestStop");
    AA(aa_close, "AAudioStream_close");
    if (!aa_builder_new || !aa_set_rate || !aa_set_channels || !aa_set_format || !aa_set_mode || !aa_set_data ||
        !aa_set_error || !aa_open || !aa_builder_delete || !aa_start || !aa_pause || !aa_stop || !aa_close) return 0;
    sound_fill = fill;
    sound_rate = rate;
    return sound_start();
}

/* ---------------------------------------------------------------- the frame and the window */
static u32 *pixels;
static int fb_w, fb_h;
static int win_w, win_h;                             /* the window, screen pixels */
static int show_x, show_y, show_w = 1, show_h = 1, shown_cols = 1, shown_rows = 1;   /* where the last frame went, and how much of it: for the fingers */

u32 *plat_framebuffer(void) { return pixels; }

u32 *plat_resize_framebuffer(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (!pixels || w != fb_w || h != fb_h) {
        if (pixels) plat_free(pixels, (usize)fb_w * fb_h * 4);
        pixels = plat_alloc((usize)w * h * 4);
        fb_w = w;
        fb_h = h;
    }
    return pixels;
}

int tough_under_cutout;

/* the part of a w x h window the frame may fill: clear of the notch, or all of it for a game that keeps clear itself */
static void safe_rect(int w, int h, int *x, int *y, int *sw, int *sh) {
    int in = !tough_under_cutout;
    int l = in ? (int)clamp64(inset_l, 0, w / 4) : 0, t = in ? (int)clamp64(inset_t, 0, h / 4) : 0;
    int r = in ? (int)clamp64(inset_r, 0, w / 4) : 0, b = in ? (int)clamp64(inset_b, 0, h / 4) : 0;
    *x = l;
    *y = t;
    *sw = w - l - r;
    *sh = h - t - b;
}

void plat_view_size(int *w, int *h) {
    int x, y;
    safe_rect(win_w, win_h, &x, &y, w, h);
}

void plat_safe_insets(int *left, int *top, int *right, int *bottom) {
    int on = tough_under_cutout;
    *left = on ? (int)clamp64(inset_l, 0, win_w / 4) : 0;
    *top = on ? (int)clamp64(inset_t, 0, win_h / 4) : 0;
    *right = on ? (int)clamp64(inset_r, 0, win_w / 4) : 0;
    *bottom = on ? (int)clamp64(inset_b, 0, win_h / 4) : 0;
}

void plat_fullscreen(int on) { (void)on; }                                  /* always */

typedef struct { WindowBuffer b; int scale, x0, y0, cols, rows; } Show;
enum { SHOW_ROWS = 64 };                                                    /* window rows a job */

/* window rows [i * SHOW_ROWS, ...): each game pixel `scale` screen pixels wide and high, black round the frame */
static void show_rows(void *ctx, int i) {
    const Show *s = ctx;
    int y1 = (int)min64((i + 1) * SHOW_ROWS, s->b.h), x1 = s->x0 + s->cols * s->scale;
    for (int y = i * SHOW_ROWS; y < y1; y++) {
        int sy = y >= s->y0 ? (y - s->y0) / s->scale : s->rows;
        const u32 *src = pixels + (i64)sy * fb_w;
        if (s->b.format == 4) {                                             /* RGB 565 */
            u16 *d = (u16 *)s->b.bits + (i64)y * s->b.stride;
            if (sy >= s->rows) { for (int x = 0; x < s->b.w; x++) d[x] = 0; continue; }
            for (int x = 0; x < s->x0; x++) d[x] = 0;
            u16 *o = d + s->x0;
            for (int x = 0; x < s->cols; x++) {
                u32 c = src[x];
                u16 v = (u16)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
                for (int k = 0; k < s->scale; k++) *o++ = v;
            }
            for (int x = x1; x < s->b.w; x++) d[x] = 0;
        } else {                                                            /* RGBA / RGBX 8888: red first in memory */
            u32 *d = (u32 *)s->b.bits + (i64)y * s->b.stride;
            if (sy >= s->rows) { mem_fill32(d, 0xFF000000, (usize)s->b.w); continue; }
            if (y > s->y0 && (y - s->y0) % s->scale && y > i * SHOW_ROWS) {  /* the same game row as the one above */
                mem_copy(d, d - s->b.stride, (usize)s->b.w * 4);
                continue;
            }
            mem_fill32(d, 0xFF000000, (usize)s->x0);
            u32 *o = d + s->x0;
            for (int x = 0; x < s->cols; x++) {
                u32 c = src[x];
                u32 v = 0xFF000000 | (c & 0x00FF00) | ((c >> 16) & 0xFF) | ((c & 0xFF) << 16);
                for (int k = 0; k < s->scale; k++) *o++ = v;
            }
            mem_fill32(d + x1, 0xFF000000, (usize)(s->b.w - x1));
        }
    }
}

/* The GPU's way: the frame is in a texture of the GPU's, stretched over the same part of the window the CPU's
 * way fills - a whole number of screen pixels for each of the game's, in the middle of what the notch leaves;
 * a frame drawn smaller on purpose (tough_render_scale) is stretched smoothly over all of that instead. */
static void present_gpu(void) {
    if (!surf_window || fb_w < 1 || fb_h < 1) { plat_sleep_ms(5); return; }
    int sx, sy, sw, sh;
    safe_rect(win_w, win_h, &sx, &sy, &sw, &sh);
    shown_cols = fb_w;
    shown_rows = fb_h;
    if (tough_render_scale < 100 && tough_pixel_scale) {
        if ((i64)sw * fb_h <= (i64)sh * fb_w) { show_w = sw; show_h = (int)max64((i64)fb_h * sw / fb_w, 1); }
        else { show_h = sh; show_w = (int)max64((i64)fb_w * sh / fb_h, 1); }
    } else {
        int scale = (int)max64(min64(sw / fb_w, sh / fb_h), 1);
        show_w = fb_w * scale;
        show_h = fb_h * scale;
    }
    show_x = sx + (int)max64(sw - show_w, 0) / 2;                           /* (a window that just shrank: the frame's corner is cut off) */
    show_y = sy + (int)max64(sh - show_h, 0) / 2;
    gpu_gles_view(show_x, show_y, show_w, show_h);
    gpu_present(tough_gpu ? 0 : pixels, fb_w, fb_h, win_w, win_h);          /* waits for the screen (tough_vsync) */
}

void plat_present(void) {
    Show s;
    if (tough_gpu_ready) { present_gpu(); return; }
    gate_in();
    if (!window || !pixels || ANativeWindow_lock(window, &s.b, 0) != 0) {
        gate_out();
        plat_sleep_ms(5);
        return;
    }
    int sx, sy, sw, sh;
    safe_rect(s.b.w, s.b.h, &sx, &sy, &sw, &sh);
    s.scale = (int)max64(min64(sw / fb_w, sh / fb_h), 1);
    s.cols = (int)min64(fb_w, sw / s.scale);                                /* all of it, unless the window just shrank */
    s.rows = (int)min64(fb_h, sh / s.scale);
    s.x0 = sx + (sw - s.cols * s.scale) / 2;
    s.y0 = sy + (sh - s.rows * s.scale) / 2;
    show_x = s.x0;
    show_y = s.y0;
    shown_cols = s.cols;
    shown_rows = s.rows;
    show_w = s.cols * s.scale;
    show_h = s.rows * s.scale;
    tough_parallel(show_rows, &s, (s.b.h + SHOW_ROWS - 1) / SHOW_ROWS);
    ANativeWindow_unlockAndPost(window);                                    /* waits for the screen when we are ahead of it */
    gate_out();
}

/* ---------------------------------------------------------------- input */
static int map_key(int code) {                                              /* AKEYCODE_* */
    if (code >= 29 && code <= 54) return KEY_A + (code - 29);
    if (code >= 7 && code <= 16) return KEY_0 + (code - 7);
    if (code >= 144 && code <= 153) return KEY_NUM0 + (code - 144);
    switch (code) {
    case 4: case 111: case 97: return KEY_ESC;                              /* back, Esc, a gamepad's B */
    case 62: case 96: return KEY_SPACE;                                     /* space, a gamepad's A */
    case 66: case 23: case 160: case 108: return KEY_ENTER;                 /* enter, the d-pad's centre, a gamepad's start */
    case 21: return KEY_LEFT;   case 22: return KEY_RIGHT;  case 19: return KEY_UP;   case 20: return KEY_DOWN;
    case 59: case 60: return KEY_SHIFT;    case 113: case 114: return KEY_CTRL;
    case 61: return KEY_TAB;    case 67: return KEY_BACKSPACE;
    case 85: case 127: return KEY_P;                                        /* a remote's play / pause */
    case 81: case 70: case 157: return KEY_PLUS;    case 69: case 156: return KEY_MINUS;
    case 141: return KEY_F11;
    }
    return KEY_NONE;                                                        /* the volume keys and the rest: the system's */
}

static int fb_x(f32 x) { return (int)((i64)((int)x - show_x) * shown_cols / show_w); }
static int fb_y(f32 y) { return (int)((i64)((int)y - show_y) * shown_rows / show_h); }

/* a gamepad's left stick and its d-pad (which comes as a "hat", two axes): the arrow keys */
static void handle_stick(void *e) {
    static u8 was[4];
    const int key[4] = {KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN};
    f32 x = AMotionEvent_getAxisValue(e, 0, 0) + AMotionEvent_getAxisValue(e, 15, 0);   /* AXIS_X + AXIS_HAT_X */
    f32 y = AMotionEvent_getAxisValue(e, 1, 0) + AMotionEvent_getAxisValue(e, 16, 0);   /* AXIS_Y + AXIS_HAT_Y */
    u8 now[4] = {x < -0.5f, x > 0.5f, y < -0.5f, y > 0.5f};
    for (int i = 0; i < 4; i++) {
        if (now[i] != was[i]) input_key(key[i], now[i]);                     /* only its own changes: a keyboard's arrows stay theirs */
        was[i] = now[i];
    }
}

static int handle_event(void *e) {
    int type = AInputEvent_getType(e);
    if (type == 1) {                                                        /* a key */
        int key = map_key(AKeyEvent_getKeyCode(e)), action = AKeyEvent_getAction(e);
        if (!key) return 0;
        /* As on Windows, a repeat is not a new press, even if the original
           down was lost when a system overlay took focus. */
        if (action == 0 && AKeyEvent_getRepeatCount(e) > 0) return 1;
        if (action == 0) input_key(key, 1);
        else if (action == 1) input_key(key, 0);
        return 1;
    }
    if (type != 2) return 0;
    if (AInputEvent_getSource(e) & 0x10) { handle_stick(e); return 1; }     /* a joystick */
    if (!(AInputEvent_getSource(e) & 2)) return 0;                          /* motion of a pointer: fingers, a pen, a mouse */
    tough_input_time = AMotionEvent_getEventTime(e) / 1000;
    int action = AMotionEvent_getAction(e), what = action & 0xFF, which = (action >> 8) & 0xFF;
    int n = (int)AMotionEvent_getPointerCount(e);
    if (what >= 7) {                                                        /* a mouse moving with no button down, its wheel */
        if (n > 0) input_mouse_move(fb_x(AMotionEvent_getX(e, 0)), fb_y(AMotionEvent_getY(e, 0)));
        return 1;
    }
    if (what == 3) input_cancel_samples();
    if (what == 2) {                                                      /* ACTION_MOVE may batch several samples */
        sys_size count = AMotionEvent_getHistorySize(e);
        for (sys_size h = 0; h < count; h++)
            for (int i = 0; i < n; i++)
                input_touch_move(AMotionEvent_getPointerId(e, i), fb_x(AMotionEvent_getHistoricalX(e, i, h)),
                                 fb_y(AMotionEvent_getHistoricalY(e, i, h)));
    }
    for (int i = 0; i < n; i++) {
        /* Only DOWN or the named POINTER_DOWN can start a contact. Other
           pointers in the same packet are positions, not new touches. */
        int id = AMotionEvent_getPointerId(e, (usize)i);
        int x = fb_x(AMotionEvent_getX(e, (usize)i)), y = fb_y(AMotionEvent_getY(e, (usize)i));
        if (what == 0 || (what == 5 && i == which)) input_touch(id, x, y, 1);
        else if (what == 1 || what == 3 || (what == 6 && i == which)) input_touch(id, x, y, 0);
        else input_touch_move(id, x, y);
    }
    return 1;
}

/* The window came, went or was changed for another since the game's thread last looked (under `gate`): its
 * EGL surface follows. Always dropped and made again, even for a window at the same address: the system may
 * hand the same one back with new buffers behind it. A window EGL will not take ends the GPU's part: from
 * then on the CPU draws, and shows its frames itself. */
static void window_follow(void) {
    gpu_gles_window(0);
    if (surf_window) ANativeWindow_release(surf_window);
    surf_window = 0;
    if (window) {
        if (gpu_gles_window(window)) { surf_window = window; window_taken = 1; }
        else {
            tough_gpu_ready = tough_gpu = 0;
            ANativeWindow_setBuffersGeometry(window, 0, 0, 2);
        }
    }
    __atomic_store_n(&surf_gen, window_gen, __ATOMIC_RELEASE);
}

/* Short device tests only. One budget from the first activity, including time asleep.
 * Returning through the game loop lets the game save and game_main finish its own activity. */
#ifdef TOUGH_QA_TIMEOUT_SECONDS
#if (TOUGH_QA_TIMEOUT_SECONDS) < 1 || (TOUGH_QA_TIMEOUT_SECONDS) > 120
#error "TOUGH_QA_TIMEOUT_SECONDS must be an integer from 1 to 120"
#endif
static i64 qa_started;
static i64 qa_now_us(void) {
    long ts[2];
    if (clock_gettime(7, ts)) return -1;                                   /* CLOCK_BOOTTIME */
    return (i64)ts[0] * 1000000 + ts[1] / 1000;
}
static int qa_expired(void) {
    i64 now = qa_now_us();
    return qa_started < 0 || now < qa_started || now - qa_started >= (TOUGH_QA_TIMEOUT_SECONDS) * 1000000LL;
}
#else
#define qa_expired() 0
#endif

/* the events waiting, and the window's size; 1 if there is a window to draw on and we are in front */
static int pump_once(void) {
    void *e;
    gate_in();
    while (queue && !qa_expired() && AInputQueue_getEvent(queue, &e) >= 0) {
        if (AInputQueue_preDispatchEvent(queue, e)) continue;               /* the keyboard on the screen took it */
        AInputQueue_finishEvent(queue, e, handle_event(e));
        tough_input_time = 0;
    }
    if (tough_gpu_ready && surf_gen != window_gen) window_follow();
    int have = window != 0;
    if (have) {
        win_w = ANativeWindow_getWidth(window);
        win_h = ANativeWindow_getHeight(window);
        have = win_w > 0 && win_h > 0;
    }
    gate_out();
    return have && __atomic_load_n(&resumed, __ATOMIC_ACQUIRE);
}

int plat_pump(void) {
    static int had_focus;
    int away = 0;
    while (!pump_once()) {                                                  /* put aside: wait here, silent, until we are back */
        if (qa_expired()) return 0;
        if (!away) {
            away = 1;
            input_release_all();
            input_interrupt();
            if (aa_stream) aa_pause(aa_stream);
        }
        plat_sleep_ms(20);
    }
    if (qa_expired()) return 0;
    if (away && aa_stream) aa_start(aa_stream);
    if (__atomic_exchange_n(&sound_lost, 0, __ATOMIC_ACQ_REL) && sound_fill) {
        if (aa_stream) { aa_stop(aa_stream); aa_close(aa_stream); }
        sound_start();
    }
    int focus = __atomic_load_n(&focused, __ATOMIC_ACQUIRE);
    if (had_focus && !focus) {                                              /* something of the system's on top of us */
        input_release_all();
        input_interrupt();
    }
    had_focus = focus;
    return 1;
}

int plat_init(const char *title, int w, int h) {
    (void)title;
    if (!plat_resize_framebuffer(w, h)) return 0;
    while (!pump_once()) {                                                  /* the window comes a moment after the activity */
        if (qa_expired()) return 0;
        plat_sleep_ms(10);
    }
    if (qa_expired()) return 0;
    /* The GPU, before anything has touched the window: one drawn into the CPU's way cannot be given to EGL
     * afterwards, nor the other way round. The context is made with no window at all; pump_once then puts its
     * surface on the one that is there, as it will on every later one. --gdi (were there a command line): none. */
    if (!plat_has_arg("--gdi") && (tough_gpu_ready = gpu_init(0))) {
        gate_in();
        surf_gen = window_gen - 1;
        gate_out();
        while (!pump_once()) {
            if (qa_expired()) return 0;
            plat_sleep_ms(10);
        }
    }
    return !qa_expired();
}

/* ---------------------------------------------------------------- start */
static void game_main(void *arg) {
    (void)arg;
    tough_main();
    ANativeActivity_finish(activity);                                       /* the game is over: the activity goes, and we with it */
    for (;;) { pump_once(); plat_sleep_ms(50); }
}

__attribute__((visibility("default")))
void ANativeActivity_onCreate(Activity *a, void *saved, usize saved_size) {
    static Callbacks *cb;
#ifdef TOUGH_QA_TIMEOUT_SECONDS
    if (!activity) qa_started = qa_now_us();
#endif
    (void)saved; (void)saved_size;
    cb = a->callbacks;
    cb->on_start = on_nothing;
    cb->on_resume = on_resume;
    cb->on_save_state = on_save_state;
    cb->on_pause = on_pause;
    cb->on_stop = on_pause;
    cb->on_destroy = on_destroy;
    cb->on_focus = on_focus;
    cb->on_window_created = on_window_created;
    cb->on_window_resized = on_window_changed;
    cb->on_window_redraw = on_window_changed;
    cb->on_window_destroyed = on_window_destroyed;
    cb->on_input_created = on_input_created;
    cb->on_input_destroyed = on_input_destroyed;
    cb->on_content_rect = on_content_rect;
    cb->on_config = on_config;
    cb->on_low_memory = on_nothing;
    __atomic_store_n(&density_dirty, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&text_dirty, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&locale_dirty, 1, __ATOMIC_RELEASE);
    ANativeActivity_setWindowFlags(a, 0x400, 0);                              /* fullscreen, normal screen timeout */
    gate_in();
    int continuing = activity != 0;
    if (continuing) {
        __atomic_store_n(&resumed, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&focused, 0, __ATOMIC_RELEASE);
        sync_awake();                                                       /* release the previous window */
    }
    activity = a;
    gate_out();
    if (continuing) return;                                                 /* the game thread continues in the new activity */
    usize n = str_len(a->data_path);
    if (n >= sizeof data_dir) n = sizeof data_dir - 1;
    mem_copy(data_dir, a->data_path, n);
    mkdir(data_dir, 0700);                                                  /* it may not be there before the first write */
    void *c = AConfiguration_new();
    if (c) {
        AConfiguration_fromAssetManager(c, a->assets);
        tough_tv = AConfiguration_getUiModeType(c) == 4;                    /* a television */
        AConfiguration_delete(c);
    }
    tough_vsync = 1;                                                        /* a phone's frames keep step with its screen (a game may say otherwise):
                                                                               faster only warms the hand that holds it */
    plat_thread_start(game_main, 0, 16 << 20);
}
