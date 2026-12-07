/* Plays the candidate included before it (CAND_NAME, CAND_STEPS, cand_*), as the engine would play its intro:
 * from black, once through; then a moment of black with the keys written on it, and again.
 *
 *   space / enter / click - again, now      S - its sound on / off      F - 60 FPS limit on / off
 *
 * lab_start / lab_update / lab_draw are engine/intro.c's intro_start / intro_update / intro_draw.
 *
 * For tests: --shot --shotstep=N draws the candidate N steps in (the engine plays no intro in a --shot run, and
 * this program has none of its own: tough_intro = 0). --bench plays it once and writes intro_bench.txt in the
 * working folder: how long a frame took to make, on average and at worst. */

static int lab_step, lab_on, lab_gap, lab_sound = 1, lab_voice;
static Sound *lab_snd;
static i64 lab_sum_us, lab_max_us, lab_t0;
static int lab_frames;

static void lab_start(void) {
    lab_step = 0;
    lab_on = 1;
    if (lab_voice) snd_stop(lab_voice, 0.03f);
    lab_voice = 0;
    if (!lab_sound || !tough_intro_sound) return;    /* silent */
    if (!lab_snd) lab_snd = cand_sound();
    if (lab_snd) lab_voice = snd_play(lab_snd, 0.5f, 0, 1, 0);
}

static void lab_cat(char *d, usize cap, const char *s) {
    usize n = str_len(d);
    while (*s && n + 1 < cap) d[n++] = *s++;
    d[n] = 0;
}

static void lab_bench(void) {
    char b[400] = CAND_NAME " ";
    i64 n = lab_frames > 0 ? lab_frames : 1;
    lab_cat(b, sizeof b, str_int(ik_w)); lab_cat(b, sizeof b, "x"); lab_cat(b, sizeof b, str_int(ik_h));
    lab_cat(b, sizeof b, tough_gpu ? " gpu" : " cpu");
    lab_cat(b, sizeof b, " threads "); lab_cat(b, sizeof b, str_int(tough_threads));
    lab_cat(b, sizeof b, " frames "); lab_cat(b, sizeof b, str_int(lab_frames));
    lab_cat(b, sizeof b, " picture ms avg "); lab_cat(b, sizeof b, str_fixed(lab_sum_us / n, 2, 1000));
    lab_cat(b, sizeof b, " max "); lab_cat(b, sizeof b, str_fixed(lab_max_us, 2, 1000));
    lab_cat(b, sizeof b, " frame ms avg "); lab_cat(b, sizeof b, str_fixed((plat_now_us() - lab_t0) / n, 2, 1000));
    lab_cat(b, sizeof b, " prims "); lab_cat(b, sizeof b, str_int(ik_nprim));
    lab_cat(b, sizeof b, "\r\n");
    plat_write_file("intro_bench.txt", b, str_len(b));
}

static void lab_init(void) { lab_start(); }

static void lab_update(void) {
    if (key_hit(KEY_S)) {
        lab_sound = !lab_sound;
        if (!lab_sound && lab_voice) { snd_stop(lab_voice, 0.05f); lab_voice = 0; }
    }
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
    if (key_hit(KEY_SPACE) || key_hit(KEY_ENTER) || mouse_hit()) { lab_start(); return; }
    if (lab_on) {
        if (++lab_step < CAND_STEPS) return;
        lab_on = 0;                                  /* over */
        lab_gap = 0;
        if (plat_has_arg("--bench")) { lab_bench(); tough_quit(); }
    } else if (++lab_gap >= 80) lab_start();
}

static void lab_draw(void) {
    if (!lab_on) {
        const char *a = "TOUGH INTRO: " CAND_NAME, *b = "SPACE / CLICK: AGAIN   S: SOUND   F: 60 FPS   ESC: CLOSE";
        int sa = gfx_w >= 1000 ? 3 : 2, sb = gfx_w >= 1000 ? 2 : 1;
        gfx_clear(0);
        gfx_text((gfx_w - gfx_text_width(a, sa)) / 2, gfx_h / 2 - 9 * sa, a, sa, 0x8FA3C8);
        gfx_text((gfx_w - gfx_text_width(b, sb)) / 2, gfx_h / 2 + 6 * sa, b, sb, 0x4E5B78);
        return;
    }
    if (gfx_w != ik_w || gfx_h != ik_h) ik_prepare(gfx_w, gfx_h);
    f32 t = ((f32)(lab_step - 1) + (f32)tough_alpha / FX) * (1.0f / 60);
    i64 t0 = plat_now_us();
    ik_render(t < 0 ? 0 : t);
    i64 us = plat_now_us() - t0;
    if (lab_frames++ == 0) lab_t0 = t0;
    lab_sum_us += us;
    if (lab_frames > 3 && us > lab_max_us) lab_max_us = us;
    gfx_blit(ik_px, ik_w, ik_h, 0, 0);
}

int tough_main(void) {
    tough_intro = 0;                                 /* the engine's own intro would come first */
    return tough_run("Tough intro: " CAND_NAME, 1280, 720, lab_init, lab_update, lab_draw);
}
