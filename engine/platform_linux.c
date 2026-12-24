/*
 * Tough platform layer: Linux framebuffer (x86-64 and AArch64, e.g. Raspberry Pi).
 * No libc, no X11, no Wayland: raw system calls, /dev/fb0 for the screen and
 * /dev/input/event* for keyboard and mouse. Runs from a plain text console.
 * Without a usable /dev/fb0 it can still run headless with --shot.
 * Threads are created with the clone system call directly and wait with futex.
 */
#include "tough.h"

#if defined(__x86_64__)
enum { SYS_read = 0, SYS_write = 1, SYS_close = 3, SYS_lseek = 8, SYS_mmap = 9, SYS_munmap = 11, SYS_ioctl = 16,
       SYS_nanosleep = 35, SYS_exit_group = 231, SYS_clock_gettime = 228, SYS_openat = 257, SYS_futex = 202,
       SYS_sched_getaffinity = 204, SYS_readlinkat = 267 };
static i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    i64 ret;
    register i64 r10 __asm__("r10") = d;
    register i64 r8 __asm__("r8") = e;
    register i64 r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}
__asm__(".global _start\n_start:\n xor %rbp,%rbp\n mov %rsp,%rdi\n and $-16,%rsp\n call tough_linux_start\n hlt\n");
/* i64 tough_clone(flags, stack_top, fn, arg): the child runs fn(arg) on the new stack, then exits */
__asm__(".global tough_clone\ntough_clone:\n"
        " sub $16,%rsi\n mov %rcx,8(%rsi)\n mov %rdx,(%rsi)\n"
        " mov $56,%eax\n xor %edx,%edx\n xor %r10d,%r10d\n xor %r8d,%r8d\n syscall\n"
        " test %rax,%rax\n jnz 1f\n"
        " xor %ebp,%ebp\n pop %rax\n pop %rdi\n and $-16,%rsp\n call *%rax\n"
        " mov $60,%eax\n xor %edi,%edi\n syscall\n hlt\n"
        "1: ret\n");
#elif defined(__aarch64__)
enum { SYS_read = 63, SYS_write = 64, SYS_close = 57, SYS_lseek = 62, SYS_mmap = 222, SYS_munmap = 215, SYS_ioctl = 29,
       SYS_nanosleep = 101, SYS_exit_group = 94, SYS_clock_gettime = 113, SYS_openat = 56, SYS_futex = 98,
       SYS_sched_getaffinity = 123, SYS_readlinkat = 78 };
static i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    register i64 x8 __asm__("x8") = n;
    register i64 x0 __asm__("x0") = a;
    register i64 x1 __asm__("x1") = b;
    register i64 x2 __asm__("x2") = c;
    register i64 x3 __asm__("x3") = d;
    register i64 x4 __asm__("x4") = e;
    register i64 x5 __asm__("x5") = f;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
__asm__(".global _start\n_start:\n mov x29, #0\n mov x30, #0\n mov x0, sp\n and sp, x0, #-16\n bl tough_linux_start\n brk #0\n");
__asm__(".global tough_clone\ntough_clone:\n"
        " sub x1, x1, #16\n stp x2, x3, [x1]\n"
        " mov x8, #220\n mov x2, #0\n mov x3, #0\n mov x4, #0\n svc 0\n"
        " cbnz x0, 1f\n"
        " ldp x9, x0, [sp]\n add sp, sp, #16\n mov x29, #0\n blr x9\n"
        " mov x8, #93\n mov x0, #0\n svc 0\n brk #0\n"
        "1: ret\n");
#else
#error "platform_linux.c: unsupported CPU"
#endif

#define sys3(n, a, b, c) sys6(n, (i64)(a), (i64)(b), (i64)(c), 0, 0, 0)
enum { AT_FDCWD = -100, O_RDONLY = 0, O_WRONLY = 1, O_RDWR = 2, O_CREAT = 0x40, O_TRUNC = 0x200,
       O_NONBLOCK = 0x800, O_CLOEXEC = 0x80000 };

static int argc_;
static char **argv_;
static int fb_fd = -1, tty_fd = -1, fb_w, fb_h, scr_w, scr_h, scr_bpp, scr_stride, scale = 1, off_x, off_y;
static u8 *screen;
static u32 *pixels;
static int input_fds[16], ninput;
static int mx, my;

static int open_path(const char *p, int flags) { return (int)sys6(SYS_openat, AT_FDCWD, (i64)p, flags, 0644, 0, 0); }

void tough_crash_note(const char *s) { (void)s; }      /* a crash record: Windows only, so far */
void plat_exit(int code) {
    if (tty_fd >= 0) sys3(SYS_ioctl, tty_fd, 0x4B3A, 0);                         /* KDSETMODE text */
    sys3(SYS_exit_group, code, 0, 0);
    for (;;) {}
}

void tough_linux_start(i64 *sp) {
    argc_ = (int)sp[0];
    argv_ = (char **)(sp + 1);
    plat_exit(tough_main());
}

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

void plat_free(void *p, usize size) { if (p) sys3(SYS_munmap, p, size, 0); }

void plat_keep_awake(int on) { (void)on; }
void plat_vibrate(int ms, int strength) { (void)ms; (void)strength; }   /* no motor here */
int  plat_open_url(const char *url) { (void)url; return 0; }   /* no one desktop's way to ask */

/* from the environment, after argv: LC_ALL, then LC_MESSAGES, then LANG ("tr_TR.UTF-8" gives "tr") */

const char *plat_locale(void);

const char *plat_language(void) {
    static const char *vars[3] = {"LC_ALL=", "LC_MESSAGES=", "LANG="};
    static char code[3];
    for (int v = 0; v < 3; v++)
        for (char **e = argv_ + argc_ + 1; *e; e++) {
            const char *s = *e, *k = vars[v];
            while (*k && *s == *k) { s++; k++; }
            if (*k || !(s[0] >= 'a' && s[0] <= 'z') || !(s[1] >= 'a' && s[1] <= 'z')) continue;
            code[0] = s[0];
            code[1] = s[1];
            return code;
        }
    return "en";
}

void *plat_alloc(usize size) {
    i64 p = sys6(SYS_mmap, 0, (i64)size, 3, 0x22, -1, 0);                       /* RW, PRIVATE|ANONYMOUS */
    return p < 0 && p > -4096 ? 0 : (void *)p;
}

int plat_write_file(const char *path, const void *data, usize size) {
    int fd = open_path(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return 0;
    i64 n = sys3(SYS_write, fd, data, size);
    sys3(SYS_close, fd, 0, 0);
    return n == (i64)size;
}

static void *read_whole(const char *path, usize *size) {
    int fd = open_path(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    i64 n = sys3(SYS_lseek, fd, 0, 2);                                          /* SEEK_END */
    sys3(SYS_lseek, fd, 0, 0);
    u8 *p = n >= 0 ? plat_alloc((usize)n + 1) : 0;
    i64 got = 0;
    while (p && got < n) {
        i64 r = sys3(SYS_read, fd, p + got, n - got);
        if (r <= 0) break;
        got += r;
    }
    sys3(SYS_close, fd, 0, 0);
    if (p && got != n) { plat_free(p, (usize)n + 1); p = 0; }
    if (p && size) *size = (usize)n;
    return p;
}

usize plat_memory(void) {                            /* resident pages, from /proc/self/statm */
    char b[128];
    i64 fd = sys6(SYS_openat, AT_FDCWD, (i64)"/proc/self/statm", 0, 0, 0, 0);
    if (fd < 0) return 0;
    i64 n = sys3(SYS_read, fd, b, sizeof b - 1);
    sys3(SYS_close, fd, 0, 0);
    if (n <= 0) return 0;
    b[n] = 0;
    const char *p = b;
    while (*p && *p != ' ') p++;
    return (usize)str_to_int(p + (*p == ' ')) * 4096;
}

const char *plat_beside_exe(const char *name) {
    static char full[1024];
    i64 n = sys6(SYS_readlinkat, AT_FDCWD, (i64)"/proc/self/exe", (i64)full, 700, 0, 0);
    while (n > 0 && full[n - 1] != '/') n--;
    usize k = str_len(name);
    if (n < 0 || (usize)n + k >= sizeof full) n = 0;
    mem_copy(full + n, name, k + 1);
    return full;
}

void *plat_read_file(const char *path, usize *size) {
    if (path[0] != '/') {                                                        /* next to the program first */
        char full[1024];
        i64 n = sys6(SYS_readlinkat, AT_FDCWD, (i64)"/proc/self/exe", (i64)full, 700, 0, 0);
        while (n > 0 && full[n - 1] != '/') n--;
        usize k = str_len(path);
        if (n > 0 && (usize)n + k < sizeof full) {
            mem_copy(full + n, path, k + 1);
            void *p = read_whole(full, size);
            if (p) return p;
        }
    }
    return read_whole(path, size);
}

i64 plat_now_us(void) {
    i64 ts[2];
    sys3(SYS_clock_gettime, 1, ts, 0);                                          /* CLOCK_MONOTONIC */
    return ts[0] * 1000000 + ts[1] / 1000;
}

i64 plat_utc_seconds(void) {
    i64 ts[2] = {0, 0};
    sys3(SYS_clock_gettime, 0, ts, 0);                                          /* CLOCK_REALTIME */
    return ts[0];
}

void plat_sleep_ms(int ms) {
    i64 ts[2] = {ms / 1000, (i64)(ms % 1000) * 1000000};
    sys3(SYS_nanosleep, ts, 0, 0);
}

int plat_init(const char *title, int w, int h) {
    (void)title;
    fb_w = w;
    fb_h = h;
    if (!plat_resize_framebuffer(w, h)) return 0;
    mx = w / 2;
    my = h / 2;
    char path[20] = "/dev/input/event0";
    for (int i = 0; i < 16 && ninput < 16; i++) {                               /* event0..event15 */
        if (i < 10) { path[16] = (char)('0' + i); path[17] = 0; }
        else { path[16] = '1'; path[17] = (char)('0' + i - 10); path[18] = 0; }
        int fd = open_path(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) input_fds[ninput++] = fd;
    }
    fb_fd = open_path("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fb_fd < 0) return tough_shot;                                           /* headless only for --shot */
    u32 var[40], fix[20];
    if (sys3(SYS_ioctl, fb_fd, 0x4600, var) < 0 || sys3(SYS_ioctl, fb_fd, 0x4602, fix) < 0) return tough_shot;
    scr_w = (int)var[0];
    scr_h = (int)var[1];
    scr_bpp = (int)var[6];
    scr_stride = (int)fix[12];                                                  /* line_length, byte 48 */
    if (scr_bpp != 32 && scr_bpp != 16) return tough_shot;
    i64 p = sys6(SYS_mmap, 0, (i64)scr_stride * scr_h, 3, 1, fb_fd, 0);         /* RW, SHARED */
    if (p < 0 && p > -4096) return tough_shot;
    screen = (u8 *)p;
    plat_resize_framebuffer(w, h);                                              /* recompute placement */
    tty_fd = open_path("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (tty_fd >= 0) sys3(SYS_ioctl, tty_fd, 0x4B3A, 1);                         /* KDSETMODE graphics: hide console */
    mem_set(screen, 0, (usize)scr_stride * scr_h);
    return 1;
}

static int map_key(int code) {
    static const u8 letters[26] = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50,
                                   49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
    for (int i = 0; i < 26; i++)
        if (letters[i] == code) return KEY_A + i;
    if (code >= 2 && code <= 10) return KEY_1 + (code - 2);
    switch (code) {
    case 11: return KEY_0;      case 1: return KEY_ESC;     case 57: return KEY_SPACE;
    case 28: return KEY_ENTER;  case 105: return KEY_LEFT;  case 106: return KEY_RIGHT;
    case 103: return KEY_UP;    case 108: return KEY_DOWN;  case 42: case 54: return KEY_SHIFT;
    case 29: case 97: return KEY_CTRL; case 15: return KEY_TAB; case 14: return KEY_BACKSPACE;
    case 13: case 78: return KEY_PLUS;  case 12: case 74: return KEY_MINUS;  case 87: return KEY_F11;
    case 82: return KEY_NUM0;   case 79: return KEY_NUM1;   case 80: return KEY_NUM2;   case 81: return KEY_NUM3;
    case 75: return KEY_NUM4;   case 76: return KEY_NUM5;   case 77: return KEY_NUM6;   case 71: return KEY_NUM7;
    case 72: return KEY_NUM8;   case 73: return KEY_NUM9;
    }
    return KEY_NONE;
}

int plat_pump(void) {
    struct { i64 sec, usec; u16 type, code; i32 value; } ev[32];
    for (int i = 0; i < ninput; i++) {
        for (;;) {
            i64 n = sys3(SYS_read, input_fds[i], ev, sizeof ev);
            if (n <= 0) break;
            for (int k = 0; k < (int)(n / (i64)sizeof ev[0]); k++) {
                if (ev[k].type == 1) {                                          /* EV_KEY */
                    if (ev[k].code == 0x110) input_mouse_button(ev[k].value != 0);   /* BTN_LEFT */
                    else if (ev[k].code == 0x111) input_mouse_right(ev[k].value != 0);   /* BTN_RIGHT */
                    else if (ev[k].value != 2) input_key(map_key(ev[k].code), ev[k].value != 0);
                } else if (ev[k].type == 2) {                                   /* EV_REL */
                    if (ev[k].code == 0) mx = (int)clamp64(mx + ev[k].value, 0, fb_w - 1);
                    if (ev[k].code == 1) my = (int)clamp64(my + ev[k].value, 0, fb_h - 1);
                    if (ev[k].code <= 1) input_mouse_delta(ev[k].code == 0 ? ev[k].value : 0, ev[k].code == 1 ? ev[k].value : 0);
                    if (ev[k].code == 8) input_mouse_wheel(ev[k].value);       /* REL_WHEEL */
                    else input_mouse_move(mx, my);
                }
            }
        }
    }
    return 1;
}

u32 *plat_framebuffer(void) { return pixels; }

/* the render size follows the screen: the engine asks for screen / pixel scale */
u32 *plat_resize_framebuffer(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (!pixels || w != fb_w || h != fb_h) {
        if (pixels) plat_free(pixels, (usize)fb_w * fb_h * 4);
        pixels = plat_alloc((usize)w * h * 4);
        fb_w = w;
        fb_h = h;
    }
    if (screen) {
        scale = (int)min64(scr_w / w, scr_h / h);
        if (scale < 1) scale = 1;
        off_x = (int)max64((scr_w - w * scale) / 2, 0);
        off_y = (int)max64((scr_h - h * scale) / 2, 0);
    }
    return pixels;
}

void plat_view_size(int *w, int *h) {
    *w = screen ? scr_w : fb_w;
    *h = screen ? scr_h : fb_h;
}

void plat_fullscreen(int on) { (void)on; }                                    /* the console is always full screen */

void plat_present(void) {
    if (!screen) return;
    for (int y = 0; y < fb_h; y++) {
        const u32 *src = pixels + (i64)y * fb_w;
        for (int sy = 0; sy < scale; sy++) {
            int row = off_y + y * scale + sy;
            if (row >= scr_h) return;
            u8 *dst = screen + (i64)row * scr_stride;
            if (scr_bpp == 32) {
                u32 *d = (u32 *)dst + off_x;
                for (int x = 0; x < fb_w && off_x + (x + 1) * scale <= scr_w; x++)
                    for (int sx = 0; sx < scale; sx++) *d++ = src[x];
            } else {                                                            /* RGB565 */
                u16 *d = (u16 *)dst + off_x;
                for (int x = 0; x < fb_w && off_x + (x + 1) * scale <= scr_w; x++) {
                    u32 c = src[x];
                    u16 v = (u16)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
                    for (int sx = 0; sx < scale; sx++) *d++ = v;
                }
            }
        }
    }
}

/* ---------------------------------------------------------------- threads */

i64 tough_clone(u64 flags, void *stack_top, void (*fn)(void *), void *arg);

int plat_cpu_count(void) {
    u64 mask[16] = {0};
    i64 n = sys3(SYS_sched_getaffinity, 0, sizeof mask, mask);
    int count = 0;
    for (i64 i = 0; i < n / 8; i++)
        for (u64 m = mask[i]; m; m &= m - 1) count++;
    return count > 0 ? count : 1;
}

int plat_thread_start(void (*fn)(void *), void *arg, usize stack_size) {
    usize size = stack_size ? stack_size : 256 * 1024;
    u8 *stack = plat_alloc(size);
    if (!stack) return 0;
    /* CLONE_VM | FS | FILES | SIGHAND | THREAD | SYSVSEM */
    return tough_clone(0x50F00, stack + size, fn, arg) > 0;
}

/* sound out: not yet on Linux (ALSA's device files are next); the game goes on silent */
int plat_audio_open(int rate, int frames, void (*fill)(i16 *out, int frames)) { (void)rate; (void)frames; (void)fill; return 0; }

void plat_wait(volatile i32 *addr, i32 seen) { sys6(SYS_futex, (i64)addr, 128, seen, 0, 0, 0); }   /* WAIT_PRIVATE */
void plat_wake_all(volatile i32 *addr) { sys6(SYS_futex, (i64)addr, 129, 0x7FFFFFFF, 0, 0, 0); }   /* WAKE_PRIVATE */

const char *plat_locale(void) { return plat_language(); }   /* the language alone, for now */
