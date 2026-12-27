/* Build this as a game. No window, audio device, external font or game is needed. */
#include "tough.h"

static int check_frame(int w, int h, const char *path) {
    gfx_w = w; gfx_h = h;
    intro_draw();
    gfx_flush();
    /* The sheet is dark here. The version must stay centred, above the home bar. */
    int first = w, last = 0, count = 0;
    for (int y = h - 30; y < h; y++) for (int x = 0; x < w; x++) {
        if ((gfx_fb[y * w + x] >> 16 & 255) < 65) continue;
        if (y >= h - 10) return 1;
        if (x < first) first = x;
        if (x > last) last = x;
        count++;
    }
    if (count < 35 || first + last < w - 4 || first + last > w + 2) return 2;
    return gfx_save_bmp(path) ? 0 : 3;
}

int tough_main(void) {
    tough_intro_sound = tough_gpu = 0;
    tough_threads = 1;
    gfx_fb = plat_alloc(320 * 568 * 4);
    if (!gfx_fb) return 1;
    intro_start();
    for (int i = 0; i < 240; i++) if (!intro_update()) return 2;
    int err = check_frame(320, 568, "portrait.bmp");
    if (err) return 10 + err;
    err = check_frame(568, 320, "landscape.bmp");
    if (err) return 20 + err;
    while (intro_update()) {}
    intro_draw();
    gfx_flush();
    for (int i = 0; i < gfx_w * gfx_h; i++) if (gfx_fb[i] & 0xffffff) return 30;
    plat_free(gfx_fb, 320 * 568 * 4);
    return 0;
}
