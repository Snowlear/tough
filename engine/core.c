/*
 * Tough core: input state, the thread pool and the main loop.
 *
 * The simulation runs at a fixed 60 updates per second, so game logic behaves the same on
 * every machine. Drawing is NOT tied to that rate: by default the engine draws as many frames
 * as the hardware allows, and tough_alpha tells draw() how far the current moment is between
 * the last two updates, so games can interpolate and every extra frame is a real, smoother one.
 * A frame limit is optional: tough_set_fps_limit(n) or the command line flag --fps=N.
 *
 * Every frame, draw() records commands; the queue is then executed by every core in parallel.
 */
#include "tough.h"

int tough_fps;
i64 tough_ticks;
int tough_shot;
int tough_fps_limit;             /* 0 = unlimited */
i64 tough_alpha;                 /* FX: 0 = previous update, FX = latest update */
i64 tough_draw_us, tough_present_us;
int tough_threads = 1;
int tough_pixel_scale = 1;       /* native resolution; -1 = picked so the first frame is the size asked for */
int tough_render_scale = 100;    /* percent of the window's pixels drawn */
int tough_vsync;
f32 tough_mouse_sens = 1;
static int base_w, base_h, is_fullscreen;

static u8 keys[KEY_COUNT], hits[KEY_COUNT];
static int m_x, m_y, m_down, m_hit, r_down, r_hit, wheel, m_dx, m_dy;
static f32 sens_x, sens_y;                   /* what the sensitivity left over: carried to the next step */
int tough_mouse_look;

/* ---------------------------------------------------------------- devices: a phone or tablet played here
 * Screens in pixels as they come from the maker (a Galaxy Ultra at its own default, FHD+). The cutout's strip
 * and the corners' radius are near what the systems report, not measured: enough to see what a game loses. */
const Device tough_devices[] = {
    {"iphone-17-pro-max", "iPhone 17 Pro Max", DEV_IOS, 0, 120, CUT_ISLAND, 1320, 2868, 186, 186},
    {"galaxy-s25-ultra", "Galaxy S25 Ultra", DEV_ANDROID, 0, 120, CUT_HOLE, 1080, 2340, 84, 96},
    {"iphone-17-pro", "iPhone 17 Pro", DEV_IOS, 0, 120, CUT_ISLAND, 1206, 2622, 186, 186},
    {"galaxy-a56", "Galaxy A56", DEV_ANDROID, 0, 120, CUT_HOLE, 1080, 2340, 84, 110},
    {"iphone-16", "iPhone 16", DEV_IOS, 0, 60, CUT_ISLAND, 1179, 2556, 177, 165},
    {"pixel-10", "Pixel 10", DEV_ANDROID, 0, 120, CUT_HOLE, 1080, 2424, 128, 140},
    {"iphone-17", "iPhone 17", DEV_IOS, 0, 120, CUT_ISLAND, 1206, 2622, 186, 186},
    {"galaxy-s25", "Galaxy S25", DEV_ANDROID, 0, 120, CUT_HOLE, 1080, 2340, 84, 120},
    {"redmi-note-14-pro", "Redmi Note 14 Pro", DEV_ANDROID, 0, 120, CUT_HOLE, 1220, 2712, 108, 130},
    {"iphone-air", "iPhone Air", DEV_IOS, 0, 120, CUT_ISLAND, 1260, 2736, 186, 180},
    {"galaxy-a16", "Galaxy A16", DEV_ANDROID, 0, 90, CUT_DROP, 1080, 2340, 84, 70},
    {"iphone-16e", "iPhone 16e", DEV_IOS, 0, 60, CUT_NOTCH, 1170, 2532, 141, 142},
    {"redmi-note-13", "Redmi Note 13", DEV_ANDROID, 0, 120, CUT_HOLE, 1080, 2400, 96, 110},
    {"iphone-13", "iPhone 13", DEV_IOS, 0, 60, CUT_NOTCH, 1170, 2532, 141, 142},
    {"pixel-10-pro-xl", "Pixel 10 Pro XL", DEV_ANDROID, 0, 120, CUT_HOLE, 1344, 2992, 160, 170},
    {"iphone-se", "iPhone SE", DEV_IOS, 0, 60, CUT_NONE, 750, 1334, 0, 0},
    {"galaxy-z-fold7", "Galaxy Z Fold7", DEV_ANDROID, 0, 120, CUT_HOLE, 1968, 2184, 0, 60},
    {"ipad", "iPad (A16)", DEV_IOS, 1, 60, CUT_NONE, 1640, 2360, 0, 36},
    {"galaxy-tab-s10-fe", "Galaxy Tab S10 FE", DEV_ANDROID, 1, 90, CUT_NONE, 1440, 2304, 0, 40},
    {"ipad-air-13", "iPad Air 13\"", DEV_IOS, 1, 60, CUT_NONE, 2048, 2732, 0, 36},
    {"galaxy-tab-a9-plus", "Galaxy Tab A9+", DEV_ANDROID, 1, 90, CUT_NONE, 1200, 1920, 0, 30},
    {"ipad-pro-11", "iPad Pro 11\"", DEV_IOS, 1, 120, CUT_NONE, 1668, 2420, 0, 50},
    {"xiaomi-pad-7", "Xiaomi Pad 7", DEV_ANDROID, 1, 144, CUT_NONE, 2136, 3200, 0, 56},
    {"ipad-mini", "iPad mini", DEV_IOS, 1, 60, CUT_NONE, 1488, 2266, 0, 43},
    {"galaxy-tab-s10-plus", "Galaxy Tab S10+", DEV_ANDROID, 1, 120, CUT_NONE, 1752, 2800, 0, 48},
    {"ipad-pro-13", "iPad Pro 13\"", DEV_IOS, 1, 120, CUT_NONE, 2064, 2752, 0, 50},
};
const int tough_device_count = (int)(sizeof tough_devices / sizeof tough_devices[0]);
const Device *tough_device;
int tough_device_landscape, tough_touch_screen;
static Device custom_device;                         /* --device=WxH */
static char custom_name[32];
static int dev_fw, dev_fh;                           /* the game's frame: the screen held as it is, less the cutout */

const Device *device_find(const char *id) {
    for (int i = 0; i < tough_device_count; i++) {
        const char *a = tough_devices[i].id, *b = id;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && (!*b || *b == ',' || *b == ' ' || *b == '"')) return &tough_devices[i];
    }
    return 0;
}

/* --device=ID[,landscape|,portrait] or --device=WxH[,...]: the device, its frame */
static void device_pick(void) {
    const char *a = plat_arg("--device=");
    if (!a || !*a) return;
    tough_device = device_find(a);
    if (!tough_device) {                             /* a size: an Android phone (or tablet) of that screen */
        i64 w = str_to_int(a), x = 0, h = 0;
        while (a[x] >= '0' && a[x] <= '9') x++;
        if (a[x] == 'x' || a[x] == 'X') h = str_to_int(a + x + 1);
        if (w < 120 || h < 120 || w > 8192 || h > 8192) return;
        int side = w > h;
        if (side) { i64 t = w; w = h; h = t; }
        mem_copy(custom_name, str_int(w), str_len(str_int(w)) + 1);
        usize n = str_len(custom_name);
        mem_copy(custom_name + n, " x ", 4);
        n += 3;
        mem_copy(custom_name + n, str_int(h), str_len(str_int(h)) + 1);
        Device d = {"custom", custom_name, DEV_ANDROID, (u8)(w >= 1200 && h * 10 < w * 18), 60, CUT_NONE, (u16)w, (u16)h, 0, 0};
        custom_device = d;
        tough_device = &custom_device;
        tough_device_landscape = side;
    }
    int k = 0;
    while (a[k] && a[k] != ',' && a[k] != ' ' && a[k] != '"') k++;
    if (a[k] == ',') tough_device_landscape = a[k + 1] == 'l' || a[k + 1] == 'L';
    const Device *d = tough_device;
    dev_fw = tough_device_landscape ? d->h - d->inset : d->w;
    dev_fh = tough_device_landscape ? d->w : d->h - d->inset;
}

int device_window(int avail_w, int avail_h, int *w, int *h) {
    if (!tough_device || dev_fw <= 0 || dev_fh <= 0) return 0;
    i64 mw = (i64)avail_w * 92 / 100, mh = (i64)avail_h * 84 / 100;   /* room for the title bar, the dock or taskbar */
    i64 ww = mw, hh = ww * dev_fh / dev_fw;
    if (hh > mh) { hh = mh; ww = hh * dev_fw / dev_fh; }
    *w = (int)max64(ww, 64);
    *h = (int)max64(hh, 64);
    return 1;
}

/* the screen's corners (those of the frame that are the screen's: not on the cutout's side) and an iPhone's or
 * iPad's home bar, over the frame - as the device's glass shows the game */
static void device_overlay(void) {
    const Device *d = tough_device;
    if (!d || gfx_w <= 0 || gfx_h <= 0) return;
    f32 k = (f32)gfx_w / (f32)dev_fw;
    int r = (int)(d->corner * k + 0.5f);
    if (r > gfx_w / 4) r = gfx_w / 4;
    if (r > gfx_h / 4) r = gfx_h / 4;
    int cut_top = d->inset && !tough_device_landscape, cut_left = d->inset && tough_device_landscape;
    for (int i = 0; i < r; i++) {                    /* row i from the edge: black outside the circle */
        f32 dy = (f32)r - (f32)i - 0.5f;
        int e = (int)((f32)r - tough_sqrtf((f32)(r * r) - dy * dy) + 0.5f);
        if (e <= 0) continue;
        if (!cut_top && !cut_left) gfx_rect(0, i, e, 1, 0);            /* top left */
        if (!cut_top) gfx_rect(gfx_w - e, i, e, 1, 0);                   /* top right */
        if (!cut_left) gfx_rect(0, gfx_h - 1 - i, e, 1, 0);              /* bottom left */
        gfx_rect(gfx_w - e, gfx_h - 1 - i, e, 1, 0);                     /* bottom right */
    }
    if (d->os == DEV_IOS && d->corner) {             /* the home bar: an iPhone without a button, an iPad */
        f32 pt = (f32)d->w / (d->tablet ? 820.0f : 393.0f) * k;   /* pixels to the system's point */
        int bw = (int)((d->tablet ? 320 : tough_device_landscape ? 210 : 134) * pt), bh = (int)max64((i64)(5 * pt), 2);
        int by = gfx_h - (int)(8 * pt) - bh, bx = (gfx_w - bw) / 2;
        gfx_rect(bx + bh / 2, by, bw - bh, bh, 0xB4B8C0);
        gfx_circle(bx + bh / 2, by + bh / 2, bh / 2, 0xB4B8C0);
        gfx_circle(bx + bw - bh / 2 - 1, by + bh / 2, bh / 2, 0xB4B8C0);
    }
}

/* the game's frame rate held to the device's screen */
static int fps_cap(void) {
    int f = tough_fps_limit;
    if (tough_device && (f <= 0 || f > tough_device->hz)) f = tough_device->hz;
    return f;
}

/* Preserve turns and even a complete drag between two simulation steps.
 * The existing snapshot API is independent of cancellation and overflow. */
static MouseSample samples[256];
i64 tough_step_time, tough_input_time;
int tough_steps_left;
static int sample_count;
void input_cancel_samples(void) { sample_count = -1; }
int mouse_samples(const MouseSample **out) {
    *out = samples;
    return sample_count;
}
static void sample_drag(int hit) {
    if (sample_count < 0) return;
    if (sample_count == (int)(sizeof samples / sizeof *samples)) { input_cancel_samples(); return; }
    samples[sample_count++] = (MouseSample){m_x, m_y, m_down, hit, tough_input_time};
}
static void mouse_to(int x, int y) {
    int moved = m_x != x || m_y != y;
    m_x = x; m_y = y;
    if (m_down && moved) sample_drag(0);
}
static void mouse_press(int down) {
    if (down == m_down) return;
    if (down) m_hit = 1;
    m_down = down;
    sample_drag(down);
}
static int m_raw_x, m_raw_y, m_raw_down;             /* the computer's mouse, when it is a finger (--device=) */
enum { MOUSE_FINGER = 0x7E57 };

/* ---------------------------------------------------------------- a line of text being typed (text_input_*)
 * The field's text lives here, whichever keyboard fills it: the computer's (letters through input_text, Backspace,
 * Enter and Esc through input_key) or a phone's own (its platform hands the whole text over, text_input_set, from
 * the system's thread: under a small lock). Opening and closing it is the platform's (textin_*.c). */
static char ti_text[256];
static volatile i32 ti_lock;
int tough_ti_open, tough_ti_max;
static int ti_state;
static void ti_in(void) { while (__atomic_exchange_n(&ti_lock, 1, __ATOMIC_ACQUIRE)) {} }
static void ti_out(void) { __atomic_store_n(&ti_lock, 0, __ATOMIC_RELEASE); }
static int ti_letters(const char *s) { int n = 0; for (; *s; s++) n += ((u8)*s & 0xC0) != 0x80; return n; }
void text_input_set(const char *utf8) {
    ti_in();
    int k = 0, letters = 0;
    for (; utf8[k] && k < (int)sizeof ti_text - 4; k++) {
        if (((u8)utf8[k] & 0xC0) != 0x80 && ++letters > tough_ti_max) break;
        ti_text[k] = utf8[k];
    }
    while (k > 0 && ((u8)ti_text[k - 1] & 0xC0) == 0xC0) k--;   /* never half a letter */
    ti_text[k] = 0;
    ti_out();
}
void text_input_finish(int state) { if (tough_ti_open && !ti_state) ti_state = state; }
void text_input_start(const char *initial, int max) {   /* textin_*.c: the field opens */
    tough_ti_max = max > 0 && max < 120 ? max : 120;
    text_input_set(initial ? initial : "");
    ti_state = 0;
    tough_ti_open = 1;
}
const char *text_input_text(void) {
    static char copy[256];
    ti_in();
    mem_copy(copy, ti_text, sizeof copy);
    ti_out();
    return copy;
}
int text_input_state(void) { return tough_ti_open ? ti_state : -1; }

/* a --shot run takes no input: what is typed into its window while it runs belongs to someone else */
void input_key(int key, int down) {
    if (key <= KEY_NONE || key >= KEY_COUNT || tough_shot) return;
    if (down && !keys[key] && tough_ti_open && !ti_state) {   /* the field's own keys */
        if (key == KEY_BACKSPACE) {
            ti_in();
            int len = (int)str_len(ti_text);
            while (len > 0 && ((u8)ti_text[len - 1] & 0xC0) == 0x80) len--;
            if (len > 0) len--;
            ti_text[len] = 0;
            ti_out();
        }
        if (key == KEY_ENTER) ti_state = TEXT_DONE;
        if (key == KEY_ESC) ti_state = TEXT_CANCELLED;
    }
    if (down && !keys[key]) hits[key] = 1;
    keys[key] = (u8)down;
}
void input_mouse_move(int x, int y) {
    if (tough_shot) return;
    if (!tough_device) { mouse_to(x, y); return; }
    m_raw_x = x;                                     /* a finger: it moves only while it touches */
    m_raw_y = y;
    if (m_raw_down) input_touch(MOUSE_FINGER, x, y, 1);
}
void input_mouse_button(int down) {
    if (tough_shot) return;
    if (!tough_device) { mouse_press(down); return; }
    if (down == m_raw_down) return;
    m_raw_down = down;
    input_touch(MOUSE_FINGER, m_raw_x, m_raw_y, down);
}
void input_mouse_right(int down) {
    if (tough_shot || tough_device) return;
    if (down && !r_down) r_hit = 1;
    r_down = down;
}
void input_mouse_wheel(int notches) { if (!tough_shot && !tough_device) wheel += notches; }
void input_mouse_delta(int dx, int dy) { if (!tough_shot && !tough_device) { m_dx += dx; m_dy += dy; } }
/* fingers: the ones down, and the ones let go since the last step (kept until it has seen them) */
static struct { int id, x, y; u8 down, hit; } touches[TOUCH_MAX];
static int ntouch, mouse_finger = -1;                /* the finger that is the mouse too */
int tough_interrupted, tough_tv;

static void touch_sample(int id, int x, int y, int down, int can_start) {
    if (tough_shot) return;
    int t = -1;
    for (int i = 0; i < ntouch; i++)
        if (touches[i].down && touches[i].id == id) t = i;
    if (t < 0) {
        if (!can_start || ntouch >= TOUCH_MAX) return;
        t = ntouch++;
        touches[t].id = id;
        touches[t].down = touches[t].hit = 1;
        if (mouse_finger < 0) mouse_finger = id;
    }
    touches[t].x = x;
    touches[t].y = y;
    if (!down) touches[t].down = 0;
    if (id == mouse_finger) {
        mouse_to(x, y);
        mouse_press(down);
        if (!down) mouse_finger = -1;
    }
}
void input_touch(int id, int x, int y, int down) { touch_sample(id, x, y, down, down); }
void input_touch_move(int id, int x, int y) { touch_sample(id, x, y, 1, 0); }
void input_interrupt(void) { tough_interrupted = 1; }
int touch_count(void) { return ntouch; }
int touch_x(int i) { return i >= 0 && i < ntouch ? touches[i].x : 0; }
int touch_y(int i) { return i >= 0 && i < ntouch ? touches[i].y : 0; }
int touch_down(int i) { return i >= 0 && i < ntouch && touches[i].down; }
int touch_hit(int i) { return i >= 0 && i < ntouch && touches[i].hit; }

/* letters typed since the last update step, UTF-8 */
static char typed[64];
static int ntyped;
void input_text(u32 c) {
    if (tough_shot || c < 0x20 || c == 0x7F) return;
    u8 b[4];
    int n = c < 0x80 ? (b[0] = (u8)c, 1) : c < 0x800 ? (b[0] = (u8)(0xC0 | c >> 6), b[1] = (u8)(0x80 | (c & 63)), 2)
          : (b[0] = (u8)(0xE0 | c >> 12), b[1] = (u8)(0x80 | (c >> 6 & 63)), b[2] = (u8)(0x80 | (c & 63)), 3);
    if (c > 0xFFFF) return;
    if (tough_ti_open && !ti_state) {               /* into the field too */
        ti_in();
        int len = (int)str_len(ti_text);
        if (ti_letters(ti_text) < tough_ti_max && len + n < (int)sizeof ti_text - 1) {
            for (int i = 0; i < n; i++) ti_text[len + i] = (char)b[i];
            ti_text[len + n] = 0;
        }
        ti_out();
    }
    if (ntyped + n >= (int)sizeof typed) return;
    for (int i = 0; i < n; i++) typed[ntyped++] = (char)b[i];
    typed[ntyped] = 0;
}
const char *text_typed(void) { return typed; }

void input_clear_hits(void) {
    sample_count = 0;
    mem_set(hits, 0, sizeof hits);
    ntyped = 0;
    typed[0] = 0;
    int n = 0;
    for (int i = 0; i < ntouch; i++) {                  /* the step has seen them: fingers let go leave the list */
        if (!touches[i].down) continue;
        touches[n] = touches[i];
        touches[n++].hit = 0;
    }
    ntouch = n;
    tough_interrupted = 0;
    f32 vx = (f32)m_dx * tough_mouse_sens + sens_x, vy = (f32)m_dy * tough_mouse_sens + sens_y;
    sens_x = vx - (f32)(int)vx;
    sens_y = vy - (f32)(int)vy;
    m_hit = r_hit = wheel = m_dx = m_dy = 0;
}
/* No synthetic release for the next screen. Android moves only update existing contacts,
 * and a simulated finger cannot restart on a mouse move once m_raw_down is clear. */
void input_discard_pointer(void) {
    m_down = m_raw_down = m_hit = sample_count = ntouch = 0;
    mouse_finger = -1;
}
/* keys released while another window had the focus never reach us: let go of everything */
void input_release_all(void) {
    input_cancel_samples();
    mem_set(keys, 0, sizeof keys);
    m_down = r_down = m_raw_down = 0;
    for (int i = 0; i < ntouch; i++) touches[i].down = 0;
    mouse_finger = -1;
}

int key_down(int key) { return key > 0 && key < KEY_COUNT && keys[key]; }
int key_hit(int key) { return key > 0 && key < KEY_COUNT && hits[key]; }
int mouse_x(void) { return m_x; }
int mouse_y(void) { return m_y; }
int mouse_down(void) { return m_down; }
int mouse_hit(void) { return m_hit; }
int mouse_right_down(void) { return r_down; }
int mouse_right_hit(void) { return r_hit; }
int mouse_wheel(void) { return wheel; }
int mouse_dx(void) { return (int)((f32)m_dx * tough_mouse_sens + sens_x); }
int mouse_dy(void) { return (int)((f32)m_dy * tough_mouse_sens + sens_y); }

void tough_set_fps_limit(int fps) { tough_fps_limit = fps > 0 ? fps : 0; }
void tough_set_pixel_scale(int scale) { tough_pixel_scale = scale < -1 ? -1 : scale > 16 ? 16 : scale; }
void tough_set_fullscreen(int on) {                 /* a device played as: its screen is all there is */
    on = !!on;
    if (on != is_fullscreen && !tough_device) plat_fullscreen(is_fullscreen = on);
}
int tough_fullscreen(void) { return is_fullscreen; }

/* match the framebuffer to the window (or screen); returns 0 while there is nothing to draw on */
static int sync_size(void) {
    int vw, vh;
    plat_view_size(&vw, &vh);
    if (vw <= 0 || vh <= 0) return 0;                        /* minimized */
    if (tough_device) { vw = dev_fw; vh = dev_fh; }          /* the device's pixels, whatever the window's size */
    if (tough_pixel_scale < 0) tough_pixel_scale = (int)max64(min64(vw / base_w, vh / base_h), 1);
    int w = tough_pixel_scale ? (int)max64(vw / tough_pixel_scale, 1) : base_w;
    int h = tough_pixel_scale ? (int)max64(vh / tough_pixel_scale, 1) : base_h;
    int rs = (int)clamp64(tough_render_scale, 25, 100);
    if (tough_pixel_scale && rs < 100) { w = (int)max64(w * rs / 100, 1); h = (int)max64(h * rs / 100, 1); }
    if (w != gfx_w || h != gfx_h) return gfx_resize(w, h);
    return 1;
}

/* engine hotkeys, with their own edge detection (key_hit lasts until the next update step) */
static void engine_keys(void) {
    static u8 was[4];
    const int k[4] = {KEY_F11, KEY_PLUS, KEY_MINUS, KEY_G};
    for (int i = 0; i < 4; i++) {
        int down = key_down(k[i]), pressed = down && !was[i];
        was[i] = (u8)down;
        if (!pressed) continue;
        if (i == 0) tough_set_fullscreen(!is_fullscreen);      /* not for a device (tough_set_fullscreen) */
        if (i == 1 && tough_pixel_scale > 1) tough_pixel_scale--;                     /* + : sharper */
        if (i == 2 && tough_pixel_scale > 0 && tough_pixel_scale < 16) tough_pixel_scale++;   /* - : faster */
        if (i == 3 && tough_gpu_ready && tough_gpu_key) tough_gpu = !tough_gpu;             /* G : GPU / CPU, unless the game takes G */
    }
}

/* ---------------------------------------------------------------- thread pool
 * A job is fn(ctx, i) for i in [0, count). Its items are claimed from `job_next`, whose high
 * 32 bits hold the job's generation: a worker that wakes up late, still holding an older
 * generation, can never claim an item of a newer job. */

static volatile i32 job_gen;
static volatile u64 job_next;
static volatile i32 job_done;
static void (*job_fn)(void *, int);
static void *job_ctx;
static i32 job_count;

static inline void cpu_relax(void) {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
    __asm__ volatile("yield");
#endif
}

static void run_items(i32 gen) {
    u64 v = __atomic_load_n(&job_next, __ATOMIC_ACQUIRE);
    for (;;) {
        if ((i32)(v >> 32) != gen || (i32)(u32)v >= job_count) return;
        if (!__atomic_compare_exchange_n(&job_next, &v, v + 1, 1, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
        job_fn(job_ctx, (int)(u32)v);
        __atomic_fetch_add(&job_done, 1, __ATOMIC_RELEASE);
        v = __atomic_load_n(&job_next, __ATOMIC_ACQUIRE);
    }
}

static void worker_main(void *arg) {
    (void)arg;
    i32 seen = 0;
    for (;;) {
        i32 gen;
        int spins = 0;
        while ((gen = __atomic_load_n(&job_gen, __ATOMIC_ACQUIRE)) == seen) {
            if (++spins < 20000) cpu_relax();                /* frames come quickly: spin a little first */
            else plat_wait(&job_gen, seen);
        }
        seen = gen;
        run_items(gen);
    }
}

/* one job at a time: a second thread asking while the pool is busy (a background load while frames are
 * drawn on the CPU) runs its job itself */
static volatile i32 pool_busy;

void tough_parallel(void (*fn)(void *ctx, int i), void *ctx, int count) {
    if (count <= 0) return;
    if (tough_threads <= 1 || count == 1 || __atomic_exchange_n(&pool_busy, 1, __ATOMIC_ACQUIRE)) {
        for (int i = 0; i < count; i++) fn(ctx, i);
        return;
    }
    i32 gen = job_gen + 1;
    job_fn = fn;
    job_ctx = ctx;
    job_count = count;
    job_done = 0;
    __atomic_store_n(&job_next, (u64)(u32)gen << 32, __ATOMIC_RELEASE);
    __atomic_store_n(&job_gen, gen, __ATOMIC_RELEASE);
    plat_wake_all(&job_gen);
    run_items(gen);                                          /* the caller works too */
    while (__atomic_load_n(&job_done, __ATOMIC_ACQUIRE) < count) cpu_relax();
    __atomic_store_n(&pool_busy, 0, __ATOMIC_RELEASE);
}

/* ---------------------------------------------------------------- background work */

static volatile i32 bg_running;
static void (*bg_fn)(void);

static void bg_main(void *arg) {
    (void)arg;
    bg_fn();
    __atomic_store_n(&bg_running, 0, __ATOMIC_RELEASE);
}

void tough_background(void (*fn)(void)) {
    bg_fn = fn;
    __atomic_store_n(&bg_running, 1, __ATOMIC_RELEASE);
    if (!plat_thread_start(bg_main, 0, 16 << 20)) bg_main(0);   /* no thread: here and now */
}

int tough_background_done(void) { return !__atomic_load_n(&bg_running, __ATOMIC_ACQUIRE); }

static void start_threads(void) {
    const char *arg = plat_arg("--threads=");
    int want = arg ? (int)str_to_int(arg) : plat_cpu_count();
    if (want > TOUGH_MAX_THREADS) want = TOUGH_MAX_THREADS;
    tough_threads = 1;
    for (int i = 1; i < want; i++) {
        if (!plat_thread_start(worker_main, 0, 0)) break;
        tough_threads++;
    }
}

/* ---------------------------------------------------------------- main loop */

/* Wait until `deadline`: sleep while far away, then spin for precision. */
static void wait_until(i64 deadline) {
    for (;;) {
        i64 left = deadline - plat_now_us();
        if (left <= 0) return;
        if (left > 2000) plat_sleep_ms((int)((left - 1000) / 1000));
    }
}

int tough_esc_quits = 1, tough_paused, tough_gpu_key = 1;
static int quit_asked;
void tough_quit(void) { quit_asked = 1; }

/* --lastframe=PATH: every 10 seconds and on the way out, a small copy of the frame - at most 960 pixels wide,
 * each pixel the mean of up to 2 x 2 of those under it, a 24-bit BMP - written to PATH, so that a launcher can
 * show what was played last (a crash or a stop from outside still leaves one at most 10 s old). Nothing at all
 * when it is not asked for. */
int tough_private_frame;
static char lastframe[1024];
static void lastframe_save(void) {
    static u8 *b;
    static usize cap;
    if (tough_private_frame || !lastframe[0] || gfx_w <= 0 || gfx_h <= 0) return;
    if (tough_gpu) gpu_readback(gfx_fb, gfx_w, gfx_h);
    int w = gfx_w < 960 ? gfx_w : 960, h = (int)max64((i64)gfx_h * w / gfx_w, 1);
    usize row = ((usize)w * 3 + 3) & ~(usize)3, size = 54 + row * (usize)h;
    if (size > cap) {
        if (b) plat_free(b, cap);
        b = plat_alloc(size);
        cap = b ? size : 0;
        if (!b) return;
    }
    u32 hdr[13] = {(u32)size, 0, 54, 40, (u32)w, (u32)h, 1 | 24 << 16, 0, (u32)(row * (usize)h), 2835, 2835, 0, 0};
    b[0] = 'B';
    b[1] = 'M';
    mem_copy(b + 2, hdr, sizeof hdr);
    for (int y = 0; y < h; y++) {
        int y0 = (int)((i64)y * gfx_h / h), y1 = (int)max64((i64)(y + 1) * gfx_h / h, y0 + 1);
        u8 *o = b + 54 + (usize)(h - 1 - y) * row;           /* bottom-up */
        for (int x = 0; x < w; x++) {
            int x0 = (int)((i64)x * gfx_w / w), x1 = (int)max64((i64)(x + 1) * gfx_w / w, x0 + 1);
            u32 r = 0, g = 0, bl = 0, n = 0;
            int sy = (int)max64((y1 - y0) / 2, 1), sx = (int)max64((x1 - x0) / 2, 1);   /* a few, not all: cheap */
            for (int yy = y0; yy < y1; yy += sy)
                for (int xx = x0; xx < x1; xx += sx) {
                    u32 c = gfx_fb[yy * gfx_w + xx];
                    r += c >> 16 & 255; g += c >> 8 & 255; bl += c & 255; n++;
                }
            o[x * 3] = (u8)(bl / n); o[x * 3 + 1] = (u8)(g / n); o[x * 3 + 2] = (u8)(r / n);
        }
    }
    plat_write_file(lastframe, b, size);
}

/* The intro, before the game's init: the main loop's own way of stepping and drawing, with nothing of the
 * game's in it - tough_ticks stays 0 for the game. 0: the window was closed (or Esc) while it played. */
static int play_intro(void) {
    i64 last = plat_now_us(), acc = 0, next_frame = last;
    int scale = tough_pixel_scale, render = tough_render_scale;
    tough_pixel_scale = 1;                               /* at the window's own pixels, whatever the game draws at */
    tough_render_scale = 100;
    intro_start();
    for (int on = 1; on;) {
        if (!plat_pump() || quit_asked || (tough_esc_quits && key_down(KEY_ESC))) return 0;
        if (!sync_size()) { plat_sleep_ms(10); last = plat_now_us(); continue; }
        i64 now = plat_now_us();
        acc += now - last;
        last = now;
        if (acc > 200000) acc = 200000;
        while (on && acc >= TOUGH_STEP_US) {
            on = intro_update();
            audio_step();
            input_clear_hits();                          /* what is pressed meanwhile is not the game's */
            acc -= TOUGH_STEP_US;
        }
        tough_alpha = acc * FX / TOUGH_STEP_US;
        intro_draw();
        device_overlay();
        gfx_flush();
        plat_present();
        if (fps_cap() > 0) {
            next_frame += 1000000 / fps_cap();
            i64 t = plat_now_us();
            if (next_frame < t - 100000) next_frame = t;
            wait_until(next_frame);
        }
    }
    tough_alpha = 0;
    tough_pixel_scale = scale;                           /* the game's own again */
    tough_render_scale = render;
    sync_size();
    return 1;
}

int tough_run(const char *title, int w, int h, tough_fn init, tough_fn update, tough_fn draw) {
    tough_shot = plat_has_arg("--shot");
    const char *fps_arg = plat_arg("--fps=");
    if (fps_arg) tough_set_fps_limit((int)str_to_int(fps_arg));
    const char *scale_arg = plat_arg("--scale=");
    if (scale_arg) tough_set_pixel_scale((int)str_to_int(scale_arg));
    base_w = w;
    base_h = h;
    device_pick();                                              /* --device=: a phone or tablet played here */
    static char dev_title[256];
    if (tough_device) {                                         /* its name in the title; a phone's GPU settings */
        usize n = str_len(title), m = str_len(tough_device->name);
        if (n + m + 4 < sizeof dev_title) {
            mem_copy(dev_title, title, n);
            mem_copy(dev_title + n, " - ", 3);
            mem_copy(dev_title + n + 3, tough_device->name, m + 1);
            title = dev_title;
        }
        tough_msaa = 2;
        tough_shadow_size = 1024;
    }
    start_threads();                                            /* first: the GPU's start compiles on every core */
    if (!plat_init(title, w, h)) return 1;
#ifdef __ANDROID__
    tough_touch_screen = !tough_tv;
#else
    tough_touch_screen = tough_device != 0;
#endif
    tough_gpu = tough_gpu_ready && !plat_has_arg("--cpu");      /* --cpu: draw on the CPU, show via the GPU */
    audio_init();                                               /* sound out, if there is a device (or --wav=, a test) */
    gfx_init(w, h);
    sync_size();
    if (tough_intro && !tough_shot && !play_intro()) { audio_close(); return 0; }
    init();
    gfx_flush();
    int live = plat_has_arg("--live");                   /* --shot --live: real-time run, then screenshot */
    int fixed = tough_shot && !live;
    /* --shotstep=N: the shot after N update steps (150); --shots=K --shotgap=G: K shots G steps apart, saved
     * as tough_shot_01.bmp on */
    const char *sa = plat_arg("--shotstep="), *sk = plat_arg("--shots="), *sg = plat_arg("--shotgap=");
    i64 shot_at = sa ? str_to_int(sa) : 150, shot_gap = sg ? clamp64(str_to_int(sg), 1, 100000) : 20;
    int shot_n = sk ? (int)clamp64(str_to_int(sk), 1, 99) : 1, shot_k = 0;
    const char *lf = tough_shot ? 0 : plat_arg("--lastframe=");
    if (lf) {                                            /* the rest of the line on Windows: up to its quote */
        int k = 0;
        while (lf[k] && lf[k] != '"' && k < (int)sizeof lastframe - 1) { lastframe[k] = lf[k]; k++; }
        while (k > 0 && lastframe[k - 1] == ' ') k--;
        lastframe[k] = 0;
    }
    i64 lastframe_t = plat_now_us() - 5000000;          /* the first after 5 s */
    i64 last = plat_now_us(), acc = 0, fps_t = last, next_frame = last;
    int frames = 0;
    i64 steps = 0;                                       /* update steps run, paused or not */
    while (plat_pump()) {
        if (quit_asked || (tough_esc_quits && key_down(KEY_ESC))) { lastframe_save(); break; }
        engine_keys();
        if (!sync_size()) { plat_sleep_ms(10); last = plat_now_us(); continue; }
        i64 now = plat_now_us();
        acc = fixed ? TOUGH_STEP_US : acc + (now - last);
        last = now;
        if (acc > 200000) acc = 200000;                  /* don't spiral after a long stall */
        while (acc >= TOUGH_STEP_US) {
            tough_step_time = now - acc + TOUGH_STEP_US;
            tough_steps_left = (int)(acc / TOUGH_STEP_US) - 1;
            update();
            if (tough_device) tough_mouse_look = 0;              /* a phone has no mouse to look round with */
            audio_step();                                        /* --wav=: the mix keeps step with the simulation */
            input_clear_hits();
            if (!tough_paused) tough_ticks++;              /* paused: the world's clock holds */
            steps++;
            acc -= TOUGH_STEP_US;
        }
        tough_alpha = fixed || tough_paused ? FX : acc * FX / TOUGH_STEP_US;
        i64 t0 = plat_now_us();
        draw();
        device_overlay();
        gfx_flush();
        i64 t1 = plat_now_us();
        plat_present();
        i64 t2 = plat_now_us();
        tough_draw_us += (t1 - t0 - tough_draw_us) / 16;        /* smoothed */
        tough_present_us += (t2 - t1 - tough_present_us) / 16;
        frames++;
        if (now - fps_t >= 500000) {
            tough_fps = (int)((frames * 1000000LL + (now - fps_t) / 2) / (now - fps_t));
            frames = 0;
            fps_t = now;
        }
        if (lastframe[0] && now - lastframe_t >= 10000000) { lastframe_save(); lastframe_t = now; }
        if (tough_shot && steps >= shot_at + shot_k * shot_gap) {
            if (shot_n == 1) gfx_save_bmp("tough_shot.bmp");
            else {
                char name[] = "tough_shot_00.bmp";
                name[11] = (char)('0' + (shot_k + 1) / 10);
                name[12] = (char)('0' + (shot_k + 1) % 10);
                gfx_save_bmp(name);
            }
            if (++shot_k >= shot_n) break;
        }
        if (fixed) {
        } else if (fps_cap() > 0) {
            next_frame += 1000000 / fps_cap();
            i64 t = plat_now_us();
            if (next_frame < t - 100000) next_frame = t;  /* fell far behind: resync */
            wait_until(next_frame);
        } else {
            next_frame = now;
        }
    }
    audio_close();                                              /* --wav=: the file written */
    return 0;
}

/* ---------------------------------------------------------------- performance overlay */

int tough_draw_stats(int x, int y, int scale) {
    int line = 6 * scale + scale;
    int tx = gfx_text_shadow(x, y, "FPS ", scale, 0x9FB4CC);
    gfx_text_shadow(tx, y, str_int(tough_fps), scale, 0xFFFFFF);
    y += line;
    tx = gfx_text_shadow(x, y, "DRAW ", scale, 0x9FB4CC);
    tx = gfx_text_shadow(tx, y, str_fixed(tough_draw_us, 2, 1000), scale, 0xFFFFFF);
    gfx_text_shadow(tx, y, " MS", scale, 0xB9C3F0);
    y += line;
    tx = gfx_text_shadow(x, y, "SHOW ", scale, 0x9FB4CC);
    tx = gfx_text_shadow(tx, y, str_fixed(tough_present_us, 2, 1000), scale, 0xFFFFFF);
    gfx_text_shadow(tx, y, " MS", scale, 0xB9C3F0);
    y += line;
    tx = gfx_text_shadow(x, y, str_int(gfx_w), scale, 0xFFFFFF);
    tx = gfx_text_shadow(tx, y, "X", scale, 0xB9C3F0);
    tx = gfx_text_shadow(tx, y, str_int(gfx_h), scale, 0xFFFFFF);
    if (tough_gpu) {
        gfx_text_shadow(tx, y, "  GPU", scale, 0x8AC926);
    } else {
        tx = gfx_text_shadow(tx, y, "  CPU ", scale, 0x9FB4CC);
        tx = gfx_text_shadow(tx, y, str_int(tough_threads), scale, 0xFFFFFF);
        gfx_text_shadow(tx, y, " CORES", scale, 0x9FB4CC);
    }
    y += line;
    if (fps_cap()) {
        tx = gfx_text_shadow(x, y, "LIMIT ", scale, 0x8AC926);
        gfx_text_shadow(tx, y, str_int(fps_cap()), scale, 0x8AC926);
    } else gfx_text_shadow(x, y, "UNLIMITED", scale, 0x8AC926);
    return y + line;
}
