/*
 * TEST ONLY - not a platform a game ships on.
 *
 * A platform layer for trying the OpenGL ES back end (gpu_gles.c) on a desktop's Linux, where there is no
 * phone: no window, the frame is drawn through EGL into memory (Mesa's surfaceless platform; llvmpipe will
 * do), and --shot saves what the GLES renderer drew. Unlike the engine it uses the C library, since the
 * system's EGL needs it loaded anyway. Build (from the repository's root):
 *
 *   clang -O2 -std=gnu11 -ffreestanding -fno-builtin -fno-stack-protector -I engine \
 *       engine/{base,core,gfx,g3d,phys,text,audio,intro,gpu_gles,store,store_try,ads,ads_try,net,net_none,cloud,cloud_try}.c \
 *       engine/test/platform_linux_egl.c examples/city.c -o city_gles -ldl -lpthread
 *   ./city_gles --shot --window=1280x720          -> tough_shot.bmp, drawn by OpenGL ES
 *
 * Its own switches, for the parts of the back end a shot alone does not reach:
 *   --cpu            the CPU draws, the GPU shows (as on every platform); --gdi: no GPU at all
 *   --testwindow     gpu_present draws to a stand-in for the window, saved as tough_present.bmp at the end
 *   --inset=N        the frame is kept N pixels clear of the window's left and top (a notch)
 *   --relife=N       every N frames the window is taken away and given back, as when a phone's game is put aside
 *   --lose=N         at frame N the context is lost, as a phone's system may take it: everything is made again
 *   --es30, --noclipcontrol, --msblit   without ES 3.1, EXT_clip_control, EXT_multisampled_render_to_texture
 *   --msaa=N, --shadowsize=N, --renderscale=N   tough_msaa, tough_shadow_size, tough_render_scale
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "tough.h"

int gpu_gles_read_window(u32 *dst, int w, int h);
int gpu_gles_test_lose(void);
extern void (*gpu_gles_log)(const char *line);

static int argc_;
static char **argv_;
static u32 *pixels, *shown;
static int fb_w, fb_h, win_w = 1280, win_h = 720, inset, test_window, relife, lose, frame_no;

static void log_line(const char *s) { fprintf(stderr, "gles: %s\n", s); }

int plat_has_arg(const char *flag) {
    for (int i = 1; i < argc_; i++) if (!strcmp(argv_[i], flag)) return 1;
    return 0;
}
const char *plat_arg(const char *prefix) {
    size_t n = strlen(prefix);
    for (int i = 1; i < argc_; i++) if (!strncmp(argv_[i], prefix, n)) return argv_[i] + n;
    return 0;
}

void *plat_alloc(usize size) {
    void *p = mmap(0, size ? size : 1, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? 0 : p;
}
void plat_free(void *p, usize size) { if (p) munmap(p, size ? size : 1); }
void plat_exit(int code) { _exit(code); }
void tough_crash_note(const char *s) { (void)s; }
void plat_vibrate(int ms, int strength) { (void)ms; (void)strength; }
const char *plat_language(void) { return "en"; }
usize plat_memory(void) { return 0; }
i64 plat_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (i64)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
void plat_sleep_ms(int ms) { usleep((useconds_t)ms * 1000); }

static char exe_dir[1024];
const char *plat_beside_exe(const char *name) {
    static char full[2048];
    snprintf(full, sizeof full, "%s%s", exe_dir, name);
    return full;
}
int plat_write_file(const char *path, const void *data, usize size) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    size_t n = fwrite(data, 1, size, f);
    fclose(f);
    return n == size;
}
static void *read_whole(const char *path, usize *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *p = n >= 0 ? plat_alloc((usize)n + 1) : 0;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { plat_free(p, (usize)n + 1); p = 0; }
    fclose(f);
    if (p && size) *size = (usize)n;
    return p;
}
void *plat_read_file(const char *path, usize *size) {
    if (path[0] != '/') {
        void *p = read_whole(plat_beside_exe(path), size);
        if (p) return p;
    }
    return read_whole(path, size);
}

int plat_cpu_count(void) { long n = sysconf(_SC_NPROCESSORS_ONLN); return n > 0 ? (int)n : 1; }
typedef struct { void (*fn)(void *); void *arg; } Start;
static void *thread_main(void *p) { Start s = *(Start *)p; free(p); s.fn(s.arg); return 0; }
int plat_thread_start(void (*fn)(void *), void *arg, usize stack) {
    pthread_attr_t a;
    pthread_t t;
    Start *s = malloc(sizeof *s);
    s->fn = fn; s->arg = arg;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack ? stack : 1 << 20);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    return pthread_create(&t, &a, thread_main, s) == 0;
}
void plat_wait(volatile i32 *addr, i32 seen) { syscall(SYS_futex, addr, 128, seen, 0L, 0L, 0L); }
void plat_wake_all(volatile i32 *addr) { syscall(SYS_futex, addr, 129, 0x7FFFFFFF, 0L, 0L, 0L); }
int plat_audio_open(int rate, int frames, void (*fill)(i16 *out, int frames)) { (void)rate; (void)frames; (void)fill; return 0; }

u32 *plat_framebuffer(void) { return pixels; }
u32 *plat_resize_framebuffer(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (!pixels || w != fb_w || h != fb_h) {
        if (pixels) plat_free(pixels, (usize)fb_w * fb_h * 4);
        pixels = plat_alloc((usize)w * h * 4);
        fb_w = w; fb_h = h;
    }
    return pixels;
}
void plat_view_size(int *w, int *h) { *w = win_w - inset; *h = win_h - inset; }
void plat_fullscreen(int on) { (void)on; }
int plat_pump(void) { return 1; }

static void *window_handle(void) { return (void *)(((usize)win_w << 16) | (usize)win_h); }

int plat_init(const char *title, int w, int h) {
    (void)title;
    const char *a = plat_arg("--window=");
    if (a) { win_w = atoi(a); const char *x = strchr(a, 'x'); win_h = x ? atoi(x + 1) : win_w * 9 / 16; }
    else { win_w = w; win_h = h; }
    if ((a = plat_arg("--inset="))) inset = atoi(a);
    if ((a = plat_arg("--relife="))) relife = atoi(a);
    if ((a = plat_arg("--lose="))) lose = atoi(a);
    if ((a = plat_arg("--msaa="))) tough_msaa = atoi(a);
    if ((a = plat_arg("--shadowsize="))) tough_shadow_size = atoi(a);
    if ((a = plat_arg("--renderscale="))) tough_render_scale = atoi(a);
    test_window = plat_has_arg("--testwindow") || relife;
    if (!plat_resize_framebuffer(w, h)) return 0;
    setenv("EGL_PLATFORM", "surfaceless", 0);
    gpu_gles_log = log_line;
    if (!plat_has_arg("--gdi")) tough_gpu_ready = gpu_init(test_window ? window_handle() : 0);
    if (!tough_gpu_ready) fprintf(stderr, "gles: no GPU back end, the CPU draws\n");
    return 1;
}

void plat_present(void) {
    if (!tough_gpu_ready) return;
    frame_no++;
    if (relife && frame_no % relife == 0) {                 /* the window goes, a frame is "shown" without it, it comes back */
        gpu_gles_window(0);
        gpu_present(tough_gpu ? 0 : pixels, fb_w, fb_h, win_w, win_h);
        gpu_gles_window(window_handle());
    }
    if (lose && frame_no == lose) fprintf(stderr, "gles: context lost at frame %d -> %s\n", frame_no, gpu_gles_test_lose() ? "made again" : "FAILED");
    if (inset) gpu_gles_view(inset, inset, win_w - inset, win_h - inset);
    gpu_present(tough_gpu ? 0 : pixels, fb_w, fb_h, win_w, win_h);
    if (test_window) {
        if (!shown) shown = plat_alloc((usize)win_w * win_h * 4);
        gpu_gles_read_window(shown, win_w, win_h);
    }
}

int main(int argc, char **argv) {
    argc_ = argc;
    argv_ = argv;
    ssize_t n = readlink("/proc/self/exe", exe_dir, sizeof exe_dir - 1);
    while (n > 0 && exe_dir[n - 1] != '/') n--;
    exe_dir[n > 0 ? n : 0] = 0;
    int r = tough_main();
    if (shown) {                                            /* what the "window" last held, as a BMP like tough_shot.bmp */
        usize row = (usize)win_w * 4, size = 54 + row * win_h;
        u8 *b = plat_alloc(size);
        u32 hdr[13] = {(u32)size, 0, 54, 40, (u32)win_w, (u32)win_h, 1 | 32 << 16, 0, (u32)(row * win_h), 2835, 2835, 0, 0};
        b[0] = 'B'; b[1] = 'M';
        memcpy(b + 2, hdr, sizeof hdr);
        for (int y = 0; y < win_h; y++) memcpy(b + 54 + (win_h - 1 - y) * row, shown + y * win_w, row);
        plat_write_file("tough_present.bmp", b, size);
    }
    return r;
}
