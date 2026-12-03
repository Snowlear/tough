/*
 * Tough core: input state and the main loop.
 *
 * The simulation runs at a fixed 60 updates per second, so game logic behaves the same on
 * every machine. Drawing is NOT tied to that rate: by default the engine draws as many frames
 * as the hardware allows, and tough_alpha tells draw() how far the current moment is between
 * the last two updates, so games can interpolate and every extra frame is a real, smoother one.
 * A frame limit is optional: tough_set_fps_limit(n) or the command line flag --fps=N.
 */
#include "tough.h"

int tough_fps;
i64 tough_ticks;
int tough_shot;
int tough_fps_limit;             /* 0 = unlimited */
i64 tough_alpha;                 /* FX: 0 = previous update, FX = latest update */

static u8 keys[KEY_COUNT], hits[KEY_COUNT];
static int m_x, m_y, m_down, m_hit;

void input_key(int key, int down) {
    if (key <= KEY_NONE || key >= KEY_COUNT) return;
    if (down && !keys[key]) hits[key] = 1;
    keys[key] = (u8)down;
}
void input_mouse_move(int x, int y) { m_x = x; m_y = y; }
void input_mouse_button(int down) {
    if (down && !m_down) m_hit = 1;
    m_down = down;
}
void input_clear_hits(void) {
    mem_set(hits, 0, sizeof hits);
    m_hit = 0;
}

int key_down(int key) { return key > 0 && key < KEY_COUNT && keys[key]; }
int key_hit(int key) { return key > 0 && key < KEY_COUNT && hits[key]; }
int mouse_x(void) { return m_x; }
int mouse_y(void) { return m_y; }
int mouse_down(void) { return m_down; }
int mouse_hit(void) { return m_hit; }

void tough_set_fps_limit(int fps) { tough_fps_limit = fps > 0 ? fps : 0; }

/* Wait until `deadline`: sleep while far away, then spin for precision. */
static void wait_until(i64 deadline) {
    for (;;) {
        i64 left = deadline - plat_now_us();
        if (left <= 0) return;
        if (left > 2000) plat_sleep_ms((int)((left - 1000) / 1000));
    }
}

int tough_run(const char *title, int w, int h, tough_fn init, tough_fn update, tough_fn draw) {
    tough_shot = plat_has_arg("--shot");
    const char *fps_arg = plat_arg("--fps=");
    if (fps_arg) tough_set_fps_limit((int)str_to_int(fps_arg));
    if (!plat_init(title, w, h)) return 1;
    gfx_init(w, h);
    init();
    int live = plat_has_arg("--live");                   /* --shot --live: real-time run, then screenshot */
    int fixed = tough_shot && !live;
    i64 last = plat_now_us(), acc = 0, fps_t = last, next_frame = last;
    int frames = 0;
    while (plat_pump()) {
        if (key_down(KEY_ESC)) break;
        i64 now = plat_now_us();
        acc = fixed ? TOUGH_STEP_US : acc + (now - last);
        last = now;
        if (acc > 200000) acc = 200000;                  /* don't spiral after a long stall */
        while (acc >= TOUGH_STEP_US) {
            update();
            input_clear_hits();
            tough_ticks++;
            acc -= TOUGH_STEP_US;
        }
        tough_alpha = fixed ? FX : acc * FX / TOUGH_STEP_US;
        draw();
        plat_present(gfx_fb);
        frames++;
        if (now - fps_t >= 500000) {
            tough_fps = (int)((frames * 1000000LL + (now - fps_t) / 2) / (now - fps_t));
            frames = 0;
            fps_t = now;
        }
        if (tough_shot && tough_ticks >= 150) {
            gfx_save_bmp("tough_shot.bmp");
            break;
        }
        if (fixed) {
        } else if (tough_fps_limit > 0) {
            next_frame += 1000000 / tough_fps_limit;
            i64 t = plat_now_us();
            if (next_frame < t - 100000) next_frame = t;  /* fell far behind: resync */
            wait_until(next_frame);
        } else {
            next_frame = now;
        }
    }
    return 0;
}
