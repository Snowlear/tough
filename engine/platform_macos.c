/*
 * Tough platform layer: macOS (Apple silicon and Intel).
 *
 * The program links only libSystem, the system's own interface (on macOS there is no lower stable one:
 * the kernel's calls are private). The window comes from AppKit and the sound from AudioToolbox, both
 * loaded at run time and called through the Objective-C runtime by hand - no SDK headers, no frameworks
 * linked, no Objective-C compiler. The GPU (gpu_metal.c) draws into the window's layer; without one, the
 * finished framebuffer is shown through Core Graphics.
 */
#include "macos.h"

/* ---------------------------------------------------------------- libSystem */
int   open(const char *path, int flags, ...);       /* variadic: on ARM64 the mode goes on the stack */
i64   read(int fd, void *buf, usize n);
i64   write(int fd, const void *buf, usize n);
int   close(int fd);
i64   lseek(int fd, i64 off, int whence);
void *mmap(void *addr, usize len, int prot, int flags, int fd, i64 off);
int   munmap(void *addr, usize len);
int   nanosleep(const i64 *req, i64 *rem);
int   clock_gettime(int clock, i64 *ts);
void  exit(int code) __attribute__((noreturn));
u64   mach_absolute_time(void);
int   mach_timebase_info(u32 *info);
int   sysctlbyname(const char *name, void *old, usize *oldlen, void *newp, usize newlen);
int   _NSGetExecutablePath(char *buf, u32 *size);
int   pthread_attr_init(void *attr);
int   pthread_attr_destroy(void *attr);
int   pthread_attr_setstacksize(void *attr, usize size);
int   pthread_attr_setdetachstate(void *attr, int state);
int   pthread_attr_set_qos_class_np(void *attr, u32 qos, int relative);
int   pthread_create(void **thread, const void *attr, void *(*fn)(void *), void *arg);
int   task_info(u32 task, u32 flavor, void *info, u32 *count);
extern u32 mach_task_self_;

enum { O_RDONLY = 0, O_WRONLY = 1, O_CREAT = 0x200, O_TRUNC = 0x400, O_CLOEXEC = 0x1000000 };

static int argc_;
static char **argv_, **envp_;
static u32 timebase[2] = {1, 1};                     /* numer, denom: mach ticks to nanoseconds */

/* waiting on an address: os_sync_wait_on_address (macOS 14.4), else the kernel's ulock that libc++ uses */
static int (*os_wait)(void *, u64, usize, u32);
static int (*os_wake_all)(void *, usize, u32);
static int (*ulock_wait)(u32, void *, u64, u32);
static int (*ulock_wake)(u32, void *, u64);

#define SYM(var, lib, name) (*(void **)&(var) = dlsym(lib, name))

/* process entry: dyld calls main; there is no C runtime start-up of ours to run */
int main(int argc, char **argv, char **envp) {
    argc_ = argc;
    argv_ = argv;
    envp_ = envp;
    mach_timebase_info(timebase);
    if (!timebase[0] || !timebase[1]) timebase[0] = timebase[1] = 1;
    SYM(os_wait, MAC_RTLD_DEFAULT, "os_sync_wait_on_address");
    SYM(os_wake_all, MAC_RTLD_DEFAULT, "os_sync_wake_by_address_all");
    if (!os_wait || !os_wake_all) {
        os_wait = 0;
        os_wake_all = 0;
        SYM(ulock_wait, MAC_RTLD_DEFAULT, "__ulock_wait");
        SYM(ulock_wake, MAC_RTLD_DEFAULT, "__ulock_wake");
    }
    plat_exit(tough_main());
    return 0;
}

void tough_crash_note(const char *s) { (void)s; }      /* a crash record: Windows only, so far */
void plat_exit(int code) { exit(code); }

void mac_log(const char *a, const char *b) {
    write(2, "tough: ", 7);
    write(2, a, str_len(a));
    if (b) { write(2, ": ", 2); write(2, b, str_len(b)); }
    write(2, "\n", 1);
}

/* ---------------------------------------------------------------- the Objective-C runtime */
void *mac_objc_msgSend, *mac_objc_msgSend_stret;
static id (*objc_class_)(const char *);
static void *(*objc_sel_)(const char *);
static void *(*pool_push)(void);
static void (*pool_pop)(void *);
static id (*class_new)(id, const char *, usize);
static void (*class_register)(id);
static i8 (*class_method)(id, void *, void *, const char *);

void *mac_lib(const char *path) { return dlopen(path, MAC_RTLD_NOW); }
void *mac_sel(const char *name) { return objc_sel_(name); }
id mac_class(const char *name) { return objc_class_(name); }
id mac_str(const char *utf8) { return O(id, const char *)(mac_class("NSString"), S("stringWithUTF8String:"), utf8); }
void mac_release(id obj) { if (obj) O(void)(obj, S("release")); }
id mac_retain(id obj) { return obj ? O(id)(obj, S("retain")) : 0; }

MacRect mac_rect(id obj, const char *sel) {
#if defined(__x86_64__)
    MacRect r;                                        /* 32 bytes: returned through memory */
    ((void (*)(MacRect *, id, void *))mac_objc_msgSend_stret)(&r, obj, S(sel));
    return r;
#else
    return O(MacRect)(obj, S(sel));
#endif
}

int mac_runtime(void) {
    static int state;                                 /* 0 not tried, 1 ready, -1 missing */
    if (state) return state > 0;
    state = -1;
    void *objc = mac_lib("/usr/lib/libobjc.A.dylib");
    if (!objc || !mac_lib("/System/Library/Frameworks/Foundation.framework/Foundation")) return 0;
    mac_objc_msgSend = dlsym(objc, "objc_msgSend");
#if defined(__x86_64__)
    mac_objc_msgSend_stret = dlsym(objc, "objc_msgSend_stret");
    if (!mac_objc_msgSend_stret) return 0;
#endif
    SYM(objc_class_, objc, "objc_getClass");
    SYM(objc_sel_, objc, "sel_registerName");
    SYM(pool_push, objc, "objc_autoreleasePoolPush");
    SYM(pool_pop, objc, "objc_autoreleasePoolPop");
    SYM(class_new, objc, "objc_allocateClassPair");
    SYM(class_register, objc, "objc_registerClassPair");
    SYM(class_method, objc, "class_addMethod");
    if (!mac_objc_msgSend || !objc_class_ || !objc_sel_ || !pool_push || !pool_pop || !class_new || !class_register ||
        !class_method) return 0;
    state = 1;
    return 1;
}

/* ---------------------------------------------------------------- the window */
static id app, win, view, delegate, distant_past, run_mode, cpu_layer;
static void *pool;
static int quit, fb_w, fb_h, view_w = 1, view_h = 1, headless, was_key, cursor_hidden, pressed_l, pressed_r;
static f64 pts_w = 1, pts_h = 1, backing = 1, wheel_acc, dx_acc, dy_acc;
static u32 *pixels;
static u8 key_of_code[128];                          /* what a key code was taken for when it went down */

/* the delegate of the application and the window: a class made at run time */
static i8 should_close(id self, void *cmd, id sender) { (void)self; (void)cmd; (void)sender; quit = 1; return 0; }
static u64 should_terminate(id self, void *cmd, id sender) { (void)self; (void)cmd; (void)sender; quit = 1; return 0; }   /* NSTerminateCancel: we end ourselves */

static id menu_item(id menu, const char *title, const char *action, const char *key, u64 mods) {
    id it = O(id)(mac_class("NSMenuItem"), S("alloc"));
    it = O(id, id, void *, id)(it, S("initWithTitle:action:keyEquivalent:"), mac_str(title), S(action), mac_str(key));
    if (mods) O(void, u64)(it, S("setKeyEquivalentModifierMask:"), mods);
    O(void, id)(menu, S("addItem:"), it);
    mac_release(it);
    return it;
}

/* the menu bar every Mac program has: Hide and Quit, Minimize and Full Screen */
static void make_menus(const char *title) {
    id bar = O(id)(mac_class("NSMenu"), S("new"));
    id app_item = O(id)(mac_class("NSMenuItem"), S("new")), win_item = O(id)(mac_class("NSMenuItem"), S("new"));
    O(void, id)(bar, S("addItem:"), app_item);
    O(void, id)(bar, S("addItem:"), win_item);
    id app_menu = O(id)(mac_class("NSMenu"), S("new"));
    char q[160] = "Hide ";
    usize n = str_len(title);
    if (n > 120) n = 120;
    mem_copy(q + 5, title, n);
    q[5 + n] = 0;
    menu_item(app_menu, q, "hide:", "h", 0);
    mem_copy(q, "Quit ", 5);
    menu_item(app_menu, q, "terminate:", "q", 0);
    O(void, id)(app_item, S("setSubmenu:"), app_menu);
    id win_menu = O(id, id)(O(id)(mac_class("NSMenu"), S("alloc")), S("initWithTitle:"), mac_str("Window"));
    menu_item(win_menu, "Minimize", "performMiniaturize:", "m", 0);
    menu_item(win_menu, "Toggle Full Screen", "toggleFullScreen:", "f", (1u << 18) | (1u << 20));   /* control-command-F */
    O(void, id)(win_item, S("setSubmenu:"), win_menu);
    O(void, id)(app, S("setMainMenu:"), bar);
    O(void, id)(app, S("setWindowsMenu:"), win_menu);
    mac_release(app_menu);
    mac_release(win_menu);
    mac_release(app_item);
    mac_release(win_item);
    mac_release(bar);
}

static int window_up(const char *title, int w, int h) {
    if (!mac_runtime() || !mac_lib("/System/Library/Frameworks/AppKit.framework/AppKit")) return 0;
    pool = pool_push();
    app = O(id)(mac_class("NSApplication"), S("sharedApplication"));
    if (!app) return 0;
    O(i8, i64)(app, S("setActivationPolicy:"), 0);                            /* a regular app: Dock, menu bar */
    id cls = class_new(mac_class("NSObject"), "ToughDelegate", 0);
    if (cls) {
        class_method(cls, S("windowShouldClose:"), (void *)should_close, "c@:@");
        class_method(cls, S("applicationShouldTerminate:"), (void *)should_terminate, "Q@:@");
        class_register(cls);
    } else cls = mac_class("ToughDelegate");
    delegate = O(id)(O(id)(cls, S("alloc")), S("init"));
    O(void, id)(app, S("setDelegate:"), delegate);
    make_menus(title);
    O(void)(app, S("finishLaunching"));

    /* the size: as on Windows, in pixels - --window=WxH, or the game's size times what fills 3/4 of the screen */
    id screen = O(id)(mac_class("NSScreen"), S("mainScreen"));
    MacRect vis = screen ? mac_rect(screen, "visibleFrame") : (MacRect){{0, 0}, {1280, 800}};
    f64 sc = screen ? O(f64)(screen, S("backingScaleFactor")) : 1;
    if (sc < 1) sc = 1;
    const char *s = plat_arg("--scale=");
    int scale = s ? (int)str_to_int(s) : (int)(vis.s.h * sc * 3 / 4) / h;
    if (scale < 1) scale = 1;
    f64 pw = (f64)w * scale, ph = (f64)h * scale;
    const char *wa = plat_arg("--window=");                                    /* --window=1920x1080 */
    if (wa) {
        int x = str_find(wa, "x");
        pw = (f64)str_to_int(wa);
        ph = x > 0 ? (f64)str_to_int(wa + x + 1) : pw * h / w;
    }
    MacRect r = {{0, 0}, {pw / sc, ph / sc}};
    int dw, dh, device = device_window((int)vis.s.w, (int)vis.s.h, &dw, &dh);   /* a device's screen: its shape, in points */
    if (device) { r.s.w = dw; r.s.h = dh; }
    if (r.s.w > vis.s.w) { r.s.h = r.s.h * vis.s.w / r.s.w; r.s.w = vis.s.w; }
    if (r.s.h > vis.s.h - 32) { r.s.w = r.s.w * (vis.s.h - 32) / r.s.h; r.s.h = vis.s.h - 32; }
    if (r.s.w < 64) r.s.w = 64;
    if (r.s.h < 64) r.s.h = 64;
    win = O(id)(mac_class("NSWindow"), S("alloc"));
    win = O(id, MacRect, u64, u64, i8)(win, S("initWithContentRect:styleMask:backing:defer:"), r,
                                       15 /* titled, closable, miniaturizable, resizable */, 2 /* buffered */, 0);
    if (!win) return 0;
    O(void, i8)(win, S("setReleasedWhenClosed:"), 0);
    O(void, id)(win, S("setTitle:"), mac_str(title));
    O(void, id)(win, S("setDelegate:"), delegate);
    O(void, i8)(win, S("setAcceptsMouseMovedEvents:"), 1);
    if (device) {                                                               /* it keeps its shape, and is never full screen */
        O(void, MacSize)(win, S("setContentAspectRatio:"), r.s);
        O(void, u64)(win, S("setCollectionBehavior:"), 1u << 9);              /* NSWindowCollectionBehaviorFullScreenNone */
    } else O(void, u64)(win, S("setCollectionBehavior:"), 1u << 7);           /* full screen as a Space of its own */
    O(void, id)(win, S("setBackgroundColor:"), O(id)(mac_class("NSColor"), S("blackColor")));
    view = O(id)(win, S("contentView"));
    O(void)(win, S("center"));
    O(void, id)(win, S("makeKeyAndOrderFront:"), 0);
    O(void, i8)(app, S("activateIgnoringOtherApps:"), 1);
    distant_past = mac_retain(O(id)(mac_class("NSDate"), S("distantPast")));
    id *mode = dlsym(MAC_RTLD_DEFAULT, "NSDefaultRunLoopMode");
    run_mode = mode ? *mode : mac_str("kCFRunLoopDefaultMode");
    mac_retain(run_mode);
    return 1;
}

/* No GPU: the finished frame becomes the view's layer's picture (Core Graphics) */
static void *(*cf_data)(void *, const void *, i64);
static void *(*cg_provider)(void *);
static void *(*cg_image)(usize, usize, usize, usize, usize, void *, u32, void *, const f64 *, int, int);
static void *(*cg_rgb)(void);
static void (*cf_release)(void *);
static void *rgb_space;

static void cpu_layer_up(void) {
    SYM(cf_data, MAC_RTLD_DEFAULT, "CFDataCreate");
    SYM(cf_release, MAC_RTLD_DEFAULT, "CFRelease");
    SYM(cg_provider, MAC_RTLD_DEFAULT, "CGDataProviderCreateWithCFData");
    SYM(cg_image, MAC_RTLD_DEFAULT, "CGImageCreate");
    SYM(cg_rgb, MAC_RTLD_DEFAULT, "CGColorSpaceCreateDeviceRGB");
    if (!cf_data || !cf_release || !cg_provider || !cg_image || !cg_rgb) return;
    rgb_space = cg_rgb();
    O(void, i8)(view, S("setWantsLayer:"), 1);
    cpu_layer = O(id)(view, S("layer"));
    if (!cpu_layer) return;
    O(void, id)(cpu_layer, S("setContentsGravity:"), mac_str("resize"));
    O(void, id)(cpu_layer, S("setMagnificationFilter:"), mac_str("nearest"));   /* pixel-exact when stretched */
}

static void cpu_present(void) {
    if (!cpu_layer || !rgb_space) return;
    void *data = cf_data(0, pixels, (i64)fb_w * fb_h * 4);                   /* a copy: we draw the next frame at once */
    void *prov = data ? cg_provider(data) : 0;
    void *img = prov ? cg_image((usize)fb_w, (usize)fb_h, 8, 32, (usize)fb_w * 4, rgb_space,
                                (2u << 12) | 6u /* 32-bit little endian, XRGB */, prov, 0, 0, 0) : 0;
    if (img) {
        id tx = mac_class("CATransaction");
        O(void)(tx, S("begin"));
        O(void, i8)(tx, S("setDisableActions:"), 1);
        O(void, id)(cpu_layer, S("setContents:"), (id)img);
        O(void)(tx, S("commit"));
        cf_release(img);
    }
    if (prov) cf_release(prov);
    if (data) cf_release(data);
}

int plat_init(const char *title, int w, int h) {
    if (!plat_resize_framebuffer(w, h)) return 0;
    int gpu = !plat_has_arg("--gdi");                                          /* as on Windows: --gdi, no GPU at all */
    if ((tough_shot && plat_has_arg("--headless")) || !window_up(title, w, h)) {
        headless = 1;
        if (!tough_shot) return 0;
        /* Keep the requested view independent of framebuffer resizes (pixel/render scale). */
        view_w = w; view_h = h;
        const char *size = plat_arg("--window=");
        if (size) {
            int x = str_find(size, "x");
            view_w = (int)clamp64(str_to_int(size), 1, 8192);
            view_h = (int)clamp64(x > 0 ? str_to_int(size + x + 1) : (i64)view_w * h / w, 1, 8192);
        }
        if (gpu && mac_runtime()) {
            if (!pool) pool = pool_push();
            tough_gpu_ready = gpu_init(0);
        }
        return 1;
    }
    if (gpu) tough_gpu_ready = gpu_init(view);
    if (!tough_gpu_ready) cpu_layer_up();
    plat_view_size(&view_w, &view_h);
    return 1;
}

u32 *plat_resize_framebuffer(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (pixels && w == fb_w && h == fb_h) return pixels;
    if (pixels) plat_free(pixels, (usize)fb_w * fb_h * 4);
    pixels = plat_alloc((usize)w * h * 4);
    fb_w = w;
    fb_h = h;
    return pixels;
}

u32 *plat_framebuffer(void) { return pixels; }

/* the window's inside in real pixels (a Retina screen has two or three to each point of the window) */
void plat_view_size(int *w, int *h) {
    if (headless) { *w = view_w; *h = view_h; return; }
    if (O(i8)(win, S("isMiniaturized"))) { *w = *h = 0; return; }
    MacRect b = mac_rect(view, "bounds");
    f64 s = O(f64)(win, S("backingScaleFactor"));
    if (s < 1) s = 1;
    if (s != backing) {                                                         /* moved to another screen */
        backing = s;
        id layer = O(id)(view, S("layer"));
        if (layer) O(void, f64)(layer, S("setContentsScale:"), s);
    }
    pts_w = b.s.w > 1 ? b.s.w : 1;
    pts_h = b.s.h > 1 ? b.s.h : 1;
    view_w = (int)(b.s.w * s + 0.5);
    view_h = (int)(b.s.h * s + 0.5);
    *w = view_w;
    *h = view_h;
}

void plat_fullscreen(int on) {
    if (headless) return;
    int is = (int)(O(u64)(win, S("styleMask")) >> 14 & 1);                    /* NSWindowStyleMaskFullScreen */
    if (on != is) O(void, id)(win, S("toggleFullScreen:"), 0);
}

void plat_present(void) {
    if (headless && !tough_gpu_ready) return;
    if (view_w <= 0 || view_h <= 0) return;
    if (tough_gpu_ready) gpu_present(tough_gpu ? 0 : pixels, fb_w, fb_h, view_w, view_h);
    else cpu_present();
}

/* ---------------------------------------------------------------- input */

/* key codes are places on the keyboard (a US one's names), so WASD stays WASD on every layout; + and -
 * are the keys that type them */
static int map_key(u16 code, id ev) {
    static const u8 letters[26] = {0x00, 0x0B, 0x08, 0x02, 0x0E, 0x03, 0x05, 0x04, 0x22, 0x26, 0x28, 0x25, 0x2E,
                                   0x2D, 0x1F, 0x23, 0x0C, 0x0F, 0x01, 0x11, 0x20, 0x09, 0x0D, 0x07, 0x10, 0x06};
    static const u8 digits[10] = {0x1D, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19};
    static const u8 pad[10] = {0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5B, 0x5C};
    for (int i = 0; i < 10; i++)
        if (pad[i] == code) return KEY_NUM0 + i;
    switch (code) {
    case 0x35: return KEY_ESC;    case 0x31: return KEY_SPACE;  case 0x24: case 0x4C: return KEY_ENTER;
    case 0x7B: return KEY_LEFT;   case 0x7C: return KEY_RIGHT;  case 0x7E: return KEY_UP;
    case 0x7D: return KEY_DOWN;   case 0x30: return KEY_TAB;    case 0x33: return KEY_BACKSPACE;
    case 0x67: return KEY_F11;    case 0x45: return KEY_PLUS;   case 0x4E: return KEY_MINUS;
    }
    id chars = O(id)(ev, S("charactersIgnoringModifiers"));
    const char *c = chars ? O(const char *)(chars, S("UTF8String")) : 0;
    if (c && (c[0] == '+' || c[0] == '=' || c[0] == '*') && !c[1]) return KEY_PLUS;
    if (c && c[0] == '-' && !c[1]) return KEY_MINUS;
    for (int i = 0; i < 26; i++)
        if (letters[i] == code) return KEY_A + i;
    for (int i = 0; i < 10; i++)
        if (digits[i] == code) return KEY_0 + i;
    if (code == 0x18) return KEY_PLUS;
    if (code == 0x1B) return KEY_MINUS;
    return KEY_NONE;
}

/* the pointer in framebuffer pixels, from a point in the window (origin bottom left) */
static void mouse_at(id ev) {
    MacPoint p = O(MacPoint)(ev, S("locationInWindow"));
    input_mouse_move((int)(p.x * fb_w / pts_w), (int)((pts_h - p.y) * fb_h / pts_h));
}

static int inside(id ev) {
    MacPoint p = O(MacPoint)(ev, S("locationInWindow"));
    return p.x >= 0 && p.y >= 0 && p.x < pts_w && p.y < pts_h;
}

/* the letters a key typed on the keyboard's own layout (ç ğ ı İ ö ş ü on a Turkish one, shift and option
 * applied, a dead key's accent on the next letter) into text_typed and an open text_input field; arrows and
 * other function keys (U+F700..U+F8FF) and control characters are not letters */
static void typed_text(id ev) {
    id chars = O(id)(ev, S("characters"));
    const u8 *c = chars ? (const u8 *)O(const char *)(chars, S("UTF8String")) : 0;
    while (c && *c) {
        u32 cp = *c++;
        int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : cp >= 0xC0 ? 1 : 0;
        cp &= more == 3 ? 7 : more == 2 ? 15 : more == 1 ? 31 : 127;
        while (more-- && (*c & 0xC0) == 0x80) cp = cp << 6 | (*c++ & 63);
        if (cp < 0xF700 || cp > 0xF8FF) input_text(cp);
    }
}

/* returns 1 when the event goes on to AppKit (moving the window, the menu's keys, ...) */
static int handle(id ev, u64 type) {
    if (type == 10 || type == 11) {                                             /* key down, key up */
        u16 code = O(u16)(ev, S("keyCode"));
        u64 mods = O(u64)(ev, S("modifierFlags"));
        if (code >= 128) return 0;
        if (type == 11) {
            if (key_of_code[code]) input_key(key_of_code[code], 0);
            key_of_code[code] = 0;
            return (mods & (1u << 20)) != 0;
        }
        if (mods & (1u << 20)) return 1;                                        /* command: the menu's (Q, H, M) */
        typed_text(ev);                                                         /* letters, held keys repeating too */
        if (O(i8)(ev, S("isARepeat"))) return 0;
        int k = map_key(code, ev);
        key_of_code[code] = (u8)k;
        input_key(k, 1);
        return 0;                                                               /* ours: no beep for an unhandled key */
    }
    if (type == 12) {                                                           /* a modifier key */
        u16 code = O(u16)(ev, S("keyCode"));
        u64 mods = O(u64)(ev, S("modifierFlags"));
        if (code == 0x38 || code == 0x3C) input_key(KEY_SHIFT, (mods & (1u << 17)) != 0);
        if (code == 0x3B || code == 0x3E) input_key(KEY_CTRL, (mods & (1u << 18)) != 0);
        return 1;
    }
    if (O(id)(ev, S("window")) != win) return 1;
    switch (type) {
    case 1: case 3:                                                             /* left, right button down */
        if (!inside(ev)) return 1;                                              /* the title bar: AppKit's */
        mouse_at(ev);
        if (type == 1) { pressed_l = 1; input_mouse_button(1); }
        else { pressed_r = 1; input_mouse_right(1); }
        return 1;
    case 2: if (pressed_l) { mouse_at(ev); input_mouse_button(0); pressed_l = 0; } return 1;
    case 4: if (pressed_r) { mouse_at(ev); input_mouse_right(0); pressed_r = 0; } return 1;
    case 5: case 6: case 7: case 27: {                                          /* moved, dragged */
        if (!cursor_hidden) mouse_at(ev);                                       /* held still while looking round */
        dx_acc += O(f64)(ev, S("deltaX")) * backing;                            /* the mouse's own motion, in pixels */
        dy_acc += O(f64)(ev, S("deltaY")) * backing;
        int dx = (int)dx_acc, dy = (int)dy_acc;
        dx_acc -= dx;
        dy_acc -= dy;
        if (dx || dy) input_mouse_delta(dx, dy);
        return 1;
    }
    case 22: {                                                                  /* the wheel: + away from you */
        f64 d = O(f64)(ev, S("deltaY"));
        if (O(i8)(ev, S("isDirectionInvertedFromDevice"))) d = -d;            /* "natural" scrolling turned back */
        wheel_acc += d;
        for (; wheel_acc >= 1; wheel_acc -= 1) input_mouse_wheel(1);
        for (; wheel_acc <= -1; wheel_acc += 1) input_mouse_wheel(-1);
        return 1;
    }
    }
    return 1;
}

static void (*cg_associate)(int);
static i32 (*cg_warp)(MacPoint);

/* looking round with the mouse: the pointer hidden and held where it is, its motion still reported */
static void mouse_look(int on) {
    if (on == cursor_hidden) return;
    if (!cg_associate) {
        SYM(cg_associate, MAC_RTLD_DEFAULT, "CGAssociateMouseAndMouseCursorPosition");
        SYM(cg_warp, MAC_RTLD_DEFAULT, "CGWarpMouseCursorPosition");
        if (!cg_associate) return;
    }
    cursor_hidden = on;
    if (on) {
        MacRect f = mac_rect(win, "frame");
        id screens = O(id)(mac_class("NSScreen"), S("screens"));
        id first = screens ? O(id, u64)(screens, S("objectAtIndex:"), 0) : 0;
        f64 top = first ? mac_rect(first, "frame").s.h : 0;
        if (cg_warp && first) cg_warp((MacPoint){f.o.x + f.s.w / 2, top - (f.o.y + f.s.h / 2)});   /* to the middle */
        O(void)(mac_class("NSCursor"), S("hide"));
        cg_associate(0);
    } else {
        cg_associate(1);
        O(void)(mac_class("NSCursor"), S("unhide"));
    }
}

int plat_pump(void) {
    if (pool) pool_pop(pool);                                                   /* what the last frame left behind */
    pool = pool_push ? pool_push() : 0;
    if (headless) return !quit;
    for (;;) {
        id ev = O(id, u64, id, id, i8)(app, S("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0ull, distant_past, run_mode, 1);
        if (!ev) break;
        if (handle(ev, O(u64)(ev, S("type")))) O(void, id)(app, S("sendEvent:"), ev);
    }
    int key = O(i8)(win, S("isKeyWindow")) != 0;
    if (was_key && !key) {                                                      /* keys let go elsewhere never reach us */
        input_release_all();
        pressed_l = pressed_r = 0;
        for (int i = 0; i < 128; i++) key_of_code[i] = 0;
    }
    was_key = key;
    mouse_look(tough_mouse_look && key);
    return !quit;
}

/* ---------------------------------------------------------------- time, memory, files */

i64 plat_now_us(void) {
    u64 t = mach_absolute_time(), n = timebase[0], d = timebase[1];
    return (i64)((t / d * n + t % d * n / d) / 1000);
}

i64 plat_utc_seconds(void) {
    i64 ts[2] = {0, 0};
    clock_gettime(0, ts);                                                        /* CLOCK_REALTIME */
    return ts[0];
}

void plat_sleep_ms(int ms) {
    i64 ts[2] = {ms / 1000, (i64)(ms % 1000) * 1000000};
    nanosleep(ts, 0);
}

void *plat_alloc(usize size) {
    void *p = mmap(0, size, 3 /* read, write */, 0x1002 /* private, anonymous */, -1, 0);
    return p == (void *)-1 ? 0 : p;
}

void plat_free(void *p, usize size) { if (p) munmap(p, size); }

int plat_has_arg(const char *flag) {
    for (int i = 1; i < argc_; i++)
        if (str_find(argv_[i], flag) >= 0) return 1;
    return 0;
}

const char *plat_arg(const char *prefix) {
    for (int i = 1; i < argc_; i++) {
        int at = str_find(argv_[i], prefix);
        if (at >= 0) return argv_[i] + at + str_len(prefix);
    }
    return 0;
}

void plat_keep_awake(int on) { (void)on; }
void plat_vibrate(int ms, int strength) { (void)ms; (void)strength; }   /* no motor here */
int  plat_open_url(const char *url) {               /* [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:]] */
    if (!url || !mac_runtime() || !mac_lib("/System/Library/Frameworks/AppKit.framework/AppKit")) return 0;
    void *pool = pool_push();
    id u = O(id, id)(mac_class("NSURL"), S("URLWithString:"), mac_str(url));
    id ws = O(id)(mac_class("NSWorkspace"), S("sharedWorkspace"));
    int ok = u && ws && O(i8, id)(ws, S("openURL:"), u);
    pool_pop(pool);
    return ok;
}

/* the user's first language, from the system's list ("tr-TR" gives "tr"); else LANG */

const char *plat_locale(void);

const char *plat_language(void) {
    static char code[3];
    void *(*langs)(void) = 0;
    i64 (*count)(void *) = 0;
    void *(*at)(void *, i64) = 0;
    u8 (*cstr)(void *, char *, i64, u32) = 0;
    void (*rel)(void *) = 0;
    if (mac_lib("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")) {
        SYM(langs, MAC_RTLD_DEFAULT, "CFLocaleCopyPreferredLanguages");
        SYM(count, MAC_RTLD_DEFAULT, "CFArrayGetCount");
        SYM(at, MAC_RTLD_DEFAULT, "CFArrayGetValueAtIndex");
        SYM(cstr, MAC_RTLD_DEFAULT, "CFStringGetCString");
        SYM(rel, MAC_RTLD_DEFAULT, "CFRelease");
    }
    void *list = langs && count && at && cstr && rel ? langs() : 0;
    if (list) {
        char buf[32] = {0};
        int ok = count(list) > 0 && cstr(at(list, 0), buf, sizeof buf, 0x08000100 /* UTF-8 */);
        rel(list);
        if (ok && buf[0] >= 'a' && buf[0] <= 'z' && buf[1] >= 'a' && buf[1] <= 'z') {
            code[0] = buf[0];
            code[1] = buf[1];
            return code;
        }
    }
    static const char *vars[3] = {"LC_ALL=", "LC_MESSAGES=", "LANG="};
    for (int v = 0; v < 3 && envp_; v++)
        for (char **e = envp_; *e; e++) {
            const char *s = *e, *k = vars[v];
            while (*k && *s == *k) { s++; k++; }
            if (*k || !(s[0] >= 'a' && s[0] <= 'z') || !(s[1] >= 'a' && s[1] <= 'z')) continue;
            code[0] = s[0];
            code[1] = s[1];
            return code;
        }
    return "en";
}

/* the memory the program has of its own, as Activity Monitor counts it (the physical footprint) */
usize plat_memory(void) {
    u64 info[64] = {0};
    u32 count = sizeof info / 4;
    if (task_info(mach_task_self_, 22 /* TASK_VM_INFO */, info, &count) != 0) return 0;
    return count >= 38 ? (usize)info[18] : (usize)info[2];
}

/* the folder the program is in, with its '/' (n: its length) */
static usize exe_dir(char *full, usize cap) {
    u32 size = (u32)cap;
    if (_NSGetExecutablePath(full, &size) != 0) return 0;
    usize n = str_len(full);
    while (n > 0 && full[n - 1] != '/') n--;
    return n;
}

const char *plat_beside_exe(const char *name) {
    static char full[1024];
    usize n = exe_dir(full, 700), k = str_len(name);
    if (n + k >= sizeof full) n = 0;
    mem_copy(full + n, name, k + 1);
    return full;
}

int plat_write_file(const char *path, const void *data, usize size) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    usize done = 0;
    while (done < size) {
        i64 n = write(fd, (const u8 *)data + done, size - done);
        if (n <= 0) break;
        done += (usize)n;
    }
    close(fd);
    return done == size;
}

static void *read_whole(const char *path, usize *size) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    i64 n = lseek(fd, 0, 2);                                                    /* SEEK_END */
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

/* A game written on Windows opens its fonts from C:\Windows\Fonts: the Mac has most of the same faces under
 * their full names (in /System/Library/Fonts/Supplemental), and its own for the rest. */
static const char *const win_fonts[][2] = {
    {"arial.ttf", "Arial.ttf"}, {"arialbd.ttf", "Arial Bold.ttf"}, {"ariali.ttf", "Arial Italic.ttf"},
    {"arialbi.ttf", "Arial Bold Italic.ttf"}, {"ariblk.ttf", "Arial Black.ttf"},
    {"segoeui.ttf", "SFNS.ttf"}, {"segoeuib.ttf", "SFNS.ttf"}, {"segoeuil.ttf", "SFNS.ttf"},
    {"segoeuisl.ttf", "SFNS.ttf"}, {"seguisb.ttf", "SFNS.ttf"}, {"seguibl.ttf", "SFNS.ttf"},
    {"segoeuii.ttf", "SFNSItalic.ttf"}, {"segoeuiz.ttf", "SFNSItalic.ttf"}, {"segoeuivf.ttf", "SFNS.ttf"},
    {"seguivar.ttf", "SFNS.ttf"}, {"bahnschrift.ttf", "SFNS.ttf"},
    {"consola.ttf", "SFNSMono.ttf"}, {"consolab.ttf", "SFNSMono.ttf"}, {"cascadiacode.ttf", "SFNSMono.ttf"},
    {"cascadiamono.ttf", "SFNSMono.ttf"}, {"lucon.ttf", "Menlo.ttc"},
    {"times.ttf", "Times New Roman.ttf"}, {"timesbd.ttf", "Times New Roman Bold.ttf"},
    {"timesi.ttf", "Times New Roman Italic.ttf"}, {"timesbi.ttf", "Times New Roman Bold Italic.ttf"},
    {"cour.ttf", "Courier New.ttf"}, {"courbd.ttf", "Courier New Bold.ttf"}, {"couri.ttf", "Courier New Italic.ttf"},
    {"courbi.ttf", "Courier New Bold Italic.ttf"},
    {"verdana.ttf", "Verdana.ttf"}, {"verdanab.ttf", "Verdana Bold.ttf"}, {"verdanai.ttf", "Verdana Italic.ttf"},
    {"verdanaz.ttf", "Verdana Bold Italic.ttf"},
    {"georgia.ttf", "Georgia.ttf"}, {"georgiab.ttf", "Georgia Bold.ttf"}, {"georgiai.ttf", "Georgia Italic.ttf"},
    {"georgiaz.ttf", "Georgia Bold Italic.ttf"},
    {"tahoma.ttf", "Tahoma.ttf"}, {"tahomabd.ttf", "Tahoma Bold.ttf"},
    {"trebuc.ttf", "Trebuchet MS.ttf"}, {"trebucbd.ttf", "Trebuchet MS Bold.ttf"},
    {"trebucit.ttf", "Trebuchet MS Italic.ttf"}, {"trebucbi.ttf", "Trebuchet MS Bold Italic.ttf"},
    {"comic.ttf", "Comic Sans MS.ttf"}, {"comicbd.ttf", "Comic Sans MS Bold.ttf"}, {"impact.ttf", "Impact.ttf"},
};

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int same_name(const char *a, const char *b) {   /* ASCII, case ignored */
    while (*a && lower(*a) == lower(*b)) { a++; b++; }
    return *a == 0 && *b == 0;
}

static void *read_win_font(const char *path, usize *size) {
    static const char *const dirs[] = {"/System/Library/Fonts/Supplemental/", "/System/Library/Fonts/", "/Library/Fonts/"};
    const char *pre = "c:\\windows\\fonts\\";
    usize i = 0;
    for (; pre[i]; i++) {
        int c = lower(path[i]);
        if (c == '/') c = '\\';
        if (c != pre[i]) return 0;
    }
    const char *file = path + i, *mac = file;
    for (usize k = 0; k < sizeof win_fonts / sizeof win_fonts[0]; k++)
        if (same_name(file, win_fonts[k][0])) { mac = win_fonts[k][1]; break; }
    char full[512];
    usize m = str_len(mac);
    for (usize d = 0; d < 3; d++) {
        usize n = str_len(dirs[d]);
        if (n + m + 1 > sizeof full) continue;
        mem_copy(full, dirs[d], n);
        mem_copy(full + n, mac, m + 1);
        void *p = read_whole(full, size);
        if (p) return p;
    }
    return 0;
}

/* a relative path: next to the program first, then in its bundle's Resources (a .app), then from the
 * working folder */
void *plat_read_file(const char *path, usize *size) {
    if ((path[0] == 'C' || path[0] == 'c') && path[1] == ':') return read_win_font(path, size);
    if (path[0] != '/') {
        char full[1024];
        usize n = exe_dir(full, 700), k = str_len(path);
        if (n > 0 && n + k + 16 < sizeof full) {
            mem_copy(full + n, path, k + 1);
            void *p = read_whole(full, size);
            if (p) return p;
            if (n >= 16 && str_find(full + n - 16, "/Contents/MacOS/") == 0) {
                mem_copy(full + n - 6, "Resources/", 10);
                mem_copy(full + n + 4, path, k + 1);
                p = read_whole(full, size);
                if (p) return p;
            }
        }
    }
    return read_whole(path, size);
}

/* ---------------------------------------------------------------- threads */

int plat_cpu_count(void) {
    int n = 0;
    usize len = sizeof n;
    if (sysctlbyname("hw.activecpu", &n, &len, 0, 0) != 0 || n < 1) n = 1;
    return n;
}

typedef struct { void (*fn)(void *); void *arg; } ThreadStart;
static ThreadStart starts[TOUGH_MAX_THREADS];
static volatile i32 nstarts;

static void *thread_main(void *p) {
    ThreadStart *s = (ThreadStart *)p;
    s->fn(s->arg);
    return 0;
}

int plat_thread_start(void (*fn)(void *), void *arg, usize stack) {
    i32 i = __atomic_fetch_add(&nstarts, 1, __ATOMIC_RELAXED);
    if (i >= TOUGH_MAX_THREADS) return 0;
    ThreadStart *s = &starts[i];
    s->fn = fn;
    s->arg = arg;
    usize size = stack ? stack : 256 * 1024;
    size = (size + 16383) & ~(usize)16383;                                      /* whole pages */
    u64 attr[8];                                                                /* pthread_attr_t: 64 bytes */
    void *t = 0;
    pthread_attr_init(attr);
    pthread_attr_setstacksize(attr, size);
    pthread_attr_setdetachstate(attr, 2);                                       /* detached */
    pthread_attr_set_qos_class_np(attr, 0x21, 0);                               /* user-interactive: the fast cores */
    int ok = pthread_create(&t, attr, thread_main, s) == 0;
    pthread_attr_destroy(attr);
    return ok;
}

void plat_wait(volatile i32 *addr, i32 seen) {
    if (os_wait) os_wait((void *)addr, (u64)(u32)seen, 4, 0);
    else if (ulock_wait) ulock_wait(1 /* UL_COMPARE_AND_WAIT */, (void *)addr, (u64)(u32)seen, 0);
    else if (*addr == seen) plat_sleep_ms(1);
}

void plat_wake_all(volatile i32 *addr) {
    if (os_wake_all) os_wake_all((void *)addr, 4, 0);
    else if (ulock_wake) ulock_wake(1 | 0x100 /* ULF_WAKE_ALL */, (void *)addr, 0);
}

/* ---------------------------------------------------------------- sound out: AudioToolbox's audio queue
 * A few blocks queued with the system; as each comes back, the queue's own thread calls us and we fill it
 * again from the engine's mixer. No device: 0, and the game goes on silent. */

typedef struct { f64 rate; u32 format, flags, bytes_per_packet, frames_per_packet, bytes_per_frame, channels, bits, reserved; } AudioFormat;
typedef struct { u32 capacity; void *data; u32 size; void *user; u32 desc_capacity; void *descs; u32 desc_count; } AudioBlock;
typedef void (*AudioCallback)(void *, void *, AudioBlock *);
static i32 (*aq_new)(const AudioFormat *, AudioCallback, void *, void *, void *, u32, void **);
static i32 (*aq_alloc)(void *, u32, AudioBlock **);
static i32 (*aq_enqueue)(void *, AudioBlock *, u32, const void *);
static i32 (*aq_start)(void *, const void *);

#define AUDIO_BLOCKS 4
static void (*sound_fill)(i16 *, int);
static int sound_frames;

static void audio_callback(void *user, void *queue, AudioBlock *b) {
    (void)user;
    sound_fill((i16 *)b->data, sound_frames);
    b->size = (u32)sound_frames * 4;
    aq_enqueue(queue, b, 0, 0);
}

int plat_audio_open(int rate, int frames, void (*fill)(i16 *out, int frames)) {
    void *lib = mac_lib("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox");
    if (!lib) return 0;
    SYM(aq_new, lib, "AudioQueueNewOutput");
    SYM(aq_alloc, lib, "AudioQueueAllocateBuffer");
    SYM(aq_enqueue, lib, "AudioQueueEnqueueBuffer");
    SYM(aq_start, lib, "AudioQueueStart");
    if (!aq_new || !aq_alloc || !aq_enqueue || !aq_start) return 0;
    AudioFormat f = {(f64)rate, 0x6C70636D /* 'lpcm' */, 4 | 8 /* signed integer, packed */, 4, 1, 4, 2, 16, 0};
    void *queue = 0;
    sound_fill = fill;
    sound_frames = frames;
    if (aq_new(&f, audio_callback, 0, 0, 0, 0, &queue) != 0 || !queue) return 0;   /* the queue's own thread */
    for (int i = 0; i < AUDIO_BLOCKS; i++) {
        AudioBlock *b = 0;
        if (aq_alloc(queue, (u32)frames * 4, &b) != 0 || !b) return 0;
        fill((i16 *)b->data, frames);
        b->size = (u32)frames * 4;
        aq_enqueue(queue, b, 0, 0);
    }
    return aq_start(queue, 0) == 0;
}

const char *plat_locale(void) { return plat_language(); }   /* the language alone, for now */
