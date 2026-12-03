/*
 * Tough platform layer: Linux framebuffer (x86-64 and AArch64, e.g. Raspberry Pi).
 * No libc, no X11, no Wayland: raw system calls, /dev/fb0 for the screen and
 * /dev/input/event* for keyboard and mouse. Runs from a plain text console.
 * Without a usable /dev/fb0 it can still run headless with --shot.
 */
#include "tough.h"

#if defined(__x86_64__)
enum { SYS_read = 0, SYS_write = 1, SYS_close = 3, SYS_mmap = 9, SYS_ioctl = 16, SYS_nanosleep = 35,
       SYS_exit_group = 231, SYS_clock_gettime = 228, SYS_openat = 257 };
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
#elif defined(__aarch64__)
enum { SYS_read = 63, SYS_write = 64, SYS_close = 57, SYS_mmap = 222, SYS_ioctl = 29, SYS_nanosleep = 101,
       SYS_exit_group = 94, SYS_clock_gettime = 113, SYS_openat = 56 };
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
static int input_fds[16], ninput;
static int mx, my;

static int open_path(const char *p, int flags) { return (int)sys6(SYS_openat, AT_FDCWD, (i64)p, flags, 0644, 0, 0); }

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

i64 plat_now_us(void) {
    i64 ts[2];
    sys3(SYS_clock_gettime, 1, ts, 0);                                          /* CLOCK_MONOTONIC */
    return ts[0] * 1000000 + ts[1] / 1000;
}

void plat_sleep_ms(int ms) {
    i64 ts[2] = {ms / 1000, (i64)(ms % 1000) * 1000000};
    sys3(SYS_nanosleep, ts, 0, 0);
}

int plat_init(const char *title, int w, int h) {
    (void)title;
    fb_w = w;
    fb_h = h;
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
    scale = min64(scr_w / w, scr_h / h);
    if (scale < 1) scale = 1;
    off_x = (scr_w - w * scale) / 2;
    off_y = (scr_h - h * scale) / 2;
    if (off_x < 0) off_x = 0;
    if (off_y < 0) off_y = 0;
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
                    else if (ev[k].value != 2) input_key(map_key(ev[k].code), ev[k].value != 0);
                } else if (ev[k].type == 2) {                                   /* EV_REL */
                    if (ev[k].code == 0) mx = (int)clamp64(mx + ev[k].value, 0, fb_w - 1);
                    if (ev[k].code == 1) my = (int)clamp64(my + ev[k].value, 0, fb_h - 1);
                    input_mouse_move(mx, my);
                }
            }
        }
    }
    return 1;
}

void plat_present(const u32 *pixels) {
    if (!screen) return;
    for (int y = 0; y < fb_h; y++) {
        const u32 *src = pixels + (i64)y * fb_w;
        for (int sy = 0; sy < scale; sy++) {
            int row = off_y + y * scale + sy;
            if (row >= scr_h) return;
            u8 *dst = screen + (i64)row * scr_stride;
            if (scr_bpp == 32) {
                u32 *d = (u32 *)dst + off_x;
                for (int x = 0; x < fb_w; x++)
                    for (int sx = 0; sx < scale; sx++) *d++ = src[x];
            } else {                                                            /* RGB565 */
                u16 *d = (u16 *)dst + off_x;
                for (int x = 0; x < fb_w; x++) {
                    u32 c = src[x];
                    u16 v = (u16)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
                    for (int sx = 0; sx < scale; sx++) *d++ = v;
                }
            }
        }
    }
}
