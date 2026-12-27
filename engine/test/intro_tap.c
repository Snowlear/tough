/* Standalone, no window or audio device. Run from an empty build folder with
 * --wav=intro-tap.wav. The capture is normal, early tap, then the same tap muted. */
#include "tough.h"

enum { NORMAL, EARLY, MUTED, UNTOUCHED, HELD, RETAP, CANCEL, LATE, CLICK, PHONE, TESTS };
enum { W = 405, H = 720 };
static u32 original[W * H];

static int run(int trial) {
    static const int lengths[TESTS] = {282, 96, 96, 282, 282, 114, 282, 282, 96, 96};
    const MouseSample *samples;
    tough_device = trial == PHONE ? &tough_devices[0] : 0;
    tough_intro_tap = trial != NORMAL;
    tough_intro_sound = trial == NORMAL || trial == EARLY;
    intro_start();
    for (int step = 0; step < lengths[trial]; step++) {
        if (step == 0 && (trial == HELD || trial == RETAP)) input_touch(3, 20, 30, 1);
        if (trial == HELD) input_touch_move(3, 20 + step, 30);
        if (trial == RETAP && step == 23) input_touch(3, 20, 30, 0);
        if ((step == 6 && (trial == NORMAL || trial == MUTED || trial == CANCEL)) ||
            (step == 24 && trial == RETAP)) {
            input_touch(4, 20, 30, 1);                 /* both edges between updates */
            input_touch(4, 20, 30, 0);
            if (trial == CANCEL) input_cancel_samples();
        }
        if (trial == EARLY && step == 6) input_touch(3, 20, 30, 1);
        if (trial == EARLY && step == 16) input_touch(4, 60, 80, 1);
        if (trial == LATE && step == 241) input_touch(3, 20, 30, 1);
        if ((trial == CLICK || trial == PHONE) && step == 6) input_mouse_button(1);

        if (intro_update() != (step + 1 < lengths[trial])) return 1;
        if (trial <= MUTED) audio_step();
        input_clear_hits();
        if ((trial == NORMAL && step == 239) || (trial == EARLY && step == 53)) {
            tough_alpha = FX;
            intro_draw();
            gfx_flush();
            if (trial == NORMAL) mem_copy(original, gfx_fb, sizeof original);
            else {
                for (int i = 0; i < W * H; i++) if (original[i] != gfx_fb[i]) return 2;
                if (!gfx_save_bmp("intro-close.bmp")) return 3;
            }
        }
    }
    /* The next intro sees neither a held finger nor its move or release. */
    if (mouse_down() || touch_count() || mouse_hit() || mouse_samples(&samples)) return 4;
    input_touch_move(3, 33, 34);
    input_touch(3, 33, 34, 0);
    input_touch(4, 60, 80, 0);
    input_mouse_move(45, 50);                         /* --device must not recreate a held touch */
    input_mouse_button(0);
    if (mouse_down() || touch_count() || mouse_hit() || mouse_samples(&samples)) return 5;
    input_touch(3, 30, 50, 1);
    if (!mouse_hit() || !touch_hit(0)) return 6;
    input_touch(3, 30, 50, 0);
    input_clear_hits();
    return 0;
}

int tough_main(void) {
    const char *path = plat_arg("--wav=");
    if (!path) return 77;
    if (tough_intro_tap || !tough_intro_sound || !tough_intro || !gfx_resize(W, H)) return 1;
    audio_init();
    for (int i = 0; i < TESTS; i++) {
        int error = run(i);
        if (error) return 10 * (i + 1) + error;
    }
    audio_close();
    usize size;
    u8 *wav = plat_read_file(path, &size);
    enum { BYTES = AUDIO_RATE / 60 * 4 };
    if (!wav || size != 44 + (282 + 96 + 96) * BYTES) return 101;
    u8 *early = wav + 44 + 282 * BYTES;
    int sounding = 0;
    for (int i = 10 * BYTES; i < 24 * BYTES; i++) sounding |= early[i];
    if (!sounding) return 102;                        /* fade, no hard stop at the tap */
    for (int i = 31 * BYTES; i < 192 * BYTES; i++) if (early[i]) return 103;
    plat_free(wav, size + 1);
    return tough_ticks ? 104 : 0;
}
