/* The background builds and the ADB update, with two phones that are not there. No device is asked or touched: this
 * program is its own stand-in for adb. Windows; about half a minute:
 *   .\build.ps1 tools\launcher\async_test.c -Run
 *   build\windows-x64\async_test.exe --window     the launcher itself over the same games and phones
 * It makes three small games in build\async-test, updates them on both phones, and checks that the steps overlap, that
 * the window is never held up, and what each phone ends with. */
#include "tough.h"
__declspec(dllimport) i32 __stdcall QueryPerformanceFrequency(i64 *);
__declspec(dllimport) i32 __stdcall QueryPerformanceCounter(i64 *);
static i64 test_now(void) {                          /* the engine's clock starts with its window: none here */
    i64 f = 1, t = 0;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return t / f * 1000000 + t % f * 1000000 / f;
}
#define plat_now_us test_now
#define tough_main launcher_main
#include "launcher.c"
#undef tough_main

IMPORT WC *WINAPI GetCommandLineW(void);
IMPORT WH  WINAPI GetStdHandle(u32 which);
IMPORT i32 WINAPI WriteFile(WH h, const void *buf, u32 n, u32 *written, void *ov);

static void out(const char *s) { u32 n; WriteFile(GetStdHandle((u32)-11), s, (u32)str_len(s), &n, 0); }

/* what each phone has: alpha old on both, beta current on one and missing on the other, gamma old on one */
static int fake_adb(const char *line) {
    int one = has(line, "FAKE1");
    char at[1200];
    parent_of(at, sizeof at, sys_exe_path());
    join(at, sizeof at, at, one ? "fake1.size" : "fake2.size");
    if (has(line, " devices")) {
        out("List of devices attached\r\nFAKE1 device usb:1 model:Pixel_9 transport_id:1\r\n"
            "FAKE2 device usb:2 model:Galaxy_S24 transport_id:2\r\nFAKE3 unauthorized usb:3\r\n");
    } else if (has(line, " list packages")) {
        plat_sleep_ms(100);
        out("package:com.android.settings versionCode:36\r\n");
        out("package:org.tough.alpha versionCode:0\r\n");
        if (one) out("package:org.tough.beta versionCode:1\r\n");
        else out("package:org.tough.gamma versionCode:0\r\n");
    } else if (has(line, "exec-in")) {
        static char buf[1 << 16];
        u32 n = 0;
        i64 size = 0;
        while (ReadFile(GetStdHandle((u32)-10), buf, sizeof buf, &n, 0) && n) size += n;
        plat_write_file(at, str_int(size), str_len(str_int(size)));
    } else if (has(line, "stat -c")) {
        usize n = 0;
        char *t = plat_read_file(at, &n);
        if (t) { out(t); out("\r\n"); }
    } else if (has(line, "pm install")) {
        plat_sleep_ms(700);
        out("Success\r\n");
    }
    return 0;
}

static int bad;
static void check(int ok, const char *what) { out(ok ? "ok    " : "FAIL  "); out(what); out("\n"); bad += !ok; }

static Project *game(const char *base, const char *name, const char *code) {
    char dir[1100], src[1200], path[1200];
    join(dir, sizeof dir, base, name);
    join(path, sizeof path, dir, "src");
    sys_mkdirs(path);
    join(src, sizeof src, path, "main.c");
    plat_write_file(src, code, str_len(code));
    join(path, sizeof path, dir, "build");
    return add_project(name, dir, src, path, 0, 0);
}

static const char *const code_ok =
    "#include \"tough.h\"\nstatic void nothing(void) {}\n"
    "int tough_main(void) { return tough_run(\"test\", 320, 200, 0, nothing, nothing); }\n";

static char base[1100];
static void games(void) {
    parent_of(root, sizeof root, sys_exe_path());    /* build/windows-x64 is in the engine's folder */
    parent_of(root, sizeof root, root);
    parent_of(root, sizeof root, root);
    adb_program = sys_exe_path();
    join(base, sizeof base, root, "build/async-test");
    nlist = 0;
    game(base, "alpha", code_ok);
    game(base, "beta", code_ok);
    game(base, "gamma", code_ok);
    nexamples = 0;
    nproj = nlist;
    for (int i = 0; i < nproj; i++) proj[i] = list[i];
    sel = 0;
}

static i64 slowest;
static void step(void) {
    i64 t = plat_now_us();
    jobs_tick();
    mobile_tick();
    batch_tick();
    if (build_p) pump(&build_p, build_of, 1);
    t = plat_now_us() - t;
    if (t > slowest) slowest = t;
    plat_sleep_ms(5);
}
static int until_done(int *flag, int secs) {
    i64 end = plat_now_us() + (i64)secs * 1000000;
    while (*flag && plat_now_us() < end) step();
    return !*flag;
}

static void window_init(void) { init(); games(); cfg_path[0] = 0; batch_start(); }
static int shot_view;
static void window_update(void) { update(); if (shot_view && batch.lane[0].listed) batch.open = 0; }

int tough_main(void) {
    static char line[8192];
    narrow(GetCommandLineW(), line, sizeof line);
    if (has(line, " devices") || has(line, "-s FAKE")) return fake_adb(line);
    words = words_en;
    if (plat_has_arg("--window")) {
        tough_intro = 0;
        shot_view = plat_has_arg("--behind");
        int r = tough_run("Tough Launcher test", 1100, 700, window_init, window_update, draw);
        batch_stop();
        jobs_stop_all();
        return r;
    }
    games();
    if (nproj != 3 || !is_root(root)) { out("not in the engine's build folder\n"); return 1; }
    Project *a = proj[0], *b = proj[1], *c = proj[2];

    /* the update: two phones, three games, nothing waits for anything it does not need */
    i64 t0 = plat_now_us(), sent_at = 0, built_at = 0;
    int together = 0, lanes = 0, asked = 0, waited = 0;
    batch_start();
    while (batch.active && plat_now_us() - t0 < 120000000) {
        step();
        together = (int)max64(together, jobs_running(JOB_APK));
        int on = 0;
        for (int d = 0; d < batch.n; d++) on += batch.lane[d].proc != 0;
        lanes = (int)max64(lanes, on);
        if (!sent_at && batch_sends(a)) sent_at = plat_now_us();
        if (jobs_running(JOB_APK) || job_active(c, JOB_APK)) built_at = plat_now_us();
        if (!asked && a->job[JOB_APK].state == JOB_RUNNING) {   /* the same game for this computer: after its APK */
            asked = 1;
            start_build(a, 0);
            waited = later.p == a && !build_p;
        }
    }
    int build_ran = !later.p;
    check(!batch.active, "the update ends");
    check(batch.n == 2 && batch.skipped == 1, "two phones, one unauthorized");
    check(together == (int)min64(apk_limit(), 2), "APKs are built at the same time");
    check(lanes == 2, "both phones are served at the same time");
    check(sent_at && sent_at < built_at, "a finished APK is sent while another is built");
    check(waited && build_ran, "a build for this computer waits for the game's folder, then runs");
    check(batch.game[0].state[0] == UPDATED && batch.game[0].state[1] == UPDATED, "alpha: updated on both");
    check(batch.game[1].state[0] == CURRENT && batch.game[1].state[1] == ABSENT, "beta: current, not installed");
    check(batch.game[2].state[0] == ABSENT && batch.game[2].state[1] == UPDATED, "gamma: not installed, updated");
    check(b->job[JOB_APK].state == JOB_NONE, "a game no phone needs is not built");
    check(batch.errors == 0, "no errors");
    out("      the update took "); out(str_int((plat_now_us() - t0) / 1000)); out(" ms\n");
    for (i64 end = plat_now_us() + 60000000; build_p && plat_now_us() < end;) step();
    check(a->last == 1, "the build for this computer is good");

    /* Install pressed on a game that is not there */
    batch_want(1, 1);
    check(until_done(&batch.active, 60) && batch.game[1].state[1] == UPDATED, "Install: built and put on the phone");

    /* a build that fails, one that is stopped */
    plat_write_file(c->src, "int broken = ;\n", 15);
    job_add(c, JOB_APK);
    for (i64 end = plat_now_us() + 60000000; job_active(c, JOB_APK) && plat_now_us() < end;) step();
    check(c->job[JOB_APK].state == JOB_FAILED && first_error(&c->log) != 0, "a failed build says so, its error in the log");
    char apk[1400];
    apk_path(c, apk, sizeof apk);
    check(sys_exists(apk), "the last good APK is still there");
    job_add(a, JOB_APK);
    while (a->job[JOB_APK].state == JOB_QUEUED) step();
    for (int i = 0; i < 100; i++) step();
    job_stop(a, JOB_APK);
    check(a->job[JOB_APK].state == JOB_STOPPED && !job_count[JOB_APK], "a build can be stopped");
    batch_start();
    for (int i = 0; i < 300; i++) step();
    batch_stop();
    batch_finish("Cancelled");
    for (int i = 0; i < 20; i++) step();
    check(!jobs_running(JOB_APK), "a cancelled update leaves nothing building");
    jobs_stop_all();
    out("      the longest step held the window for "); out(str_int(slowest / 1000)); out(" ms\n");
    check(slowest < 250000, "the window is never held up");
    out(bad ? "FAILED\n" : "all good\n");
    return bad != 0;
}
