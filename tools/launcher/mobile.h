/* Included by launcher.c. One foreground dialog owns the project and runs one child at a time. */
#define M(en,tr) (words == words_tr ? (tr) : (en))
#define MOBILE_TITLE M("Install via ADB","ADB ile mobile yükle")
typedef struct {
    char serial[256], model[128];
    int selected, result;
} UsbDevice;

#define APK_LABEL M("Build APK","APK Derle")
enum { APK_INSTALL, APK_SAVE, APK_ONLY, APK_VERSION };
static int versions_open;
enum { USB_SCAN, APK_BUILD, USB_INSTALL, USB_CONFIRM, USB_REMOVE, USB_RETRY };
static struct {
    i64 success_until, read_started;
    Project *game;
    Proc *proc;
    int stage, count, first, next, failed, action, used, signature_error, removed_error;
    char package[256];
    i64 confirm_after;
    UsbDevice devices[256];
    char adb[1200], apk[1400], folder[1100], line[4096];
    const char *status;
} mobile;

enum { BATCH_QUERY = USB_RETRY + 1, BATCH_INSTALL };
static struct {
    int active, project, device, updated, current, skipped, errors, denied, success;
    i64 local, installed;
    char report[512];
} batch;
enum { WAITING, QUEUED, ABSENT, CURRENT, UPDATED, SKIPPED, FAILED };
typedef struct {
    char apk[1400], package[256];
    i64 version, installed[256];
    u8 state[256], wanted[256];                      /* wanted: its Install was pressed */
    int known, built;                                /* 0 not yet, 1 read / built, -1 failed */
} BatchGame;
static struct {
    BatchGame games[MAXP];
    int installing, first, focus, progress, review;
    i64 started;
    char detail[256], bash[1200];
} plan;

static void find_adb(void) {
#if defined(_WIN32)
    char home[1024], sdk[1024], local[1024];
    const char *dirs[] = {env_path(L"ANDROID_HOME", home, sizeof home),
                          env_path(L"ANDROID_SDK_ROOT", sdk, sizeof sdk),
                          env_path(L"LOCALAPPDATA", local, sizeof local)};
    const char *paths[] = {"platform-tools/adb.exe","platform-tools/adb.exe","Android/Sdk/platform-tools/adb.exe"};
#else
    const char *dirs[] = {getenv("ANDROID_HOME"), getenv("ANDROID_SDK_ROOT"), sys_home(), sys_home(), "/opt/homebrew", "/usr/local"};
    const char *paths[] = {"platform-tools/adb","platform-tools/adb","Library/Android/sdk/platform-tools/adb",
                           "Android/sdk/platform-tools/adb","bin/adb","bin/adb"};
#endif
    for (usize i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        if (!dirs[i] || !*dirs[i]) continue;
        join(mobile.adb, sizeof mobile.adb, dirs[i], paths[i]);
        if (sys_exists(mobile.adb)) return;
    }
    scpy(mobile.adb, sizeof mobile.adb, "adb");
}

static char *usb_word(char **line) {
    char *s = *line;
    while (*s == ' ' || *s == '\t') s++;
    char *end = s;
    while (*end && *end != ' ' && *end != '\t') end++;
    if (*end) *end++ = 0;
    *line = end;
    return s;
}

static void usb_device(char *line) {
    char *serial = usb_word(&line);
    char *state = usb_word(&line);
    if (!*serial || str_len(serial) >= 256) return;
    if (!seq(state,"device")) {
        if (batch.active && (seq(state,"offline") || seq(state,"unauthorized"))) batch.skipped++;
        return;
    }
    if (!batch.active && !versions_open && starts(serial,"emulator-")) return;
#if defined(__APPLE__)
    if (!batch.active && !versions_open && !has(line,"usb:") &&
        !has(serial,":") && !has(serial,"_adb-tls-connect.")) return;
#endif
    char *model = "";
    while (*line) {
        char *field = usb_word(&line);
        if (starts(field,"model:")) model = field + 6;
    }
    for (int i = 0; i < mobile.count; i++) if (seq(serial, mobile.devices[i].serial)) return;
    if (mobile.count >= 256) return;
    UsbDevice *d = &mobile.devices[mobile.count++];
    scpy(d->serial, sizeof d->serial, serial);
    scpy(d->model, sizeof d->model, model);
    d->selected = 1;
    d->result = 0;
}

static void usb_scan(void) {
    batch.report[0] = 0;
    mobile.success_until = 0;
    find_adb();
    mobile.count = mobile.first = mobile.used = 0;
    mobile.stage = USB_SCAN;
    mobile.read_started = plat_now_us();
    const char *args[] = {mobile.adb, "devices", "-l", 0};
    mobile.proc = proc_start(args, mobile.game->dir);
    mobile.status = mobile.proc ? M("Scanning ADB…","ADB taranıyor…")
        : M("ADB missing. Install Android SDK Platform-Tools.","ADB bulunamadı. Android SDK Platform-Tools kurun.");
}

#include "wireless.h"

static void install_next(void) {
    while (mobile.next < mobile.count) {
        UsbDevice *d = &mobile.devices[mobile.next++];
        if (!d->selected) continue;
        const char *args[] = {mobile.adb, "-s", d->serial, "install", "-r", mobile.apk, 0};
        log_say(&mobile.game->log, K_CMD, "adb install: ", d->serial, 0);
        mobile.package[0] = 0;
        mobile.stage = USB_INSTALL;
        mobile.used = 0;
        mobile.proc = proc_start(args, mobile.game->dir);
        if (mobile.proc) {
            mobile.status = M("Installing…","Yükleniyor…");
            d->result = 1;
            return;
        }
        d->result = -1;
        mobile.failed++;
    }
    if (mobile.failed) {
        mobile.status = mobile.removed_error
            ? M("Removed, but reinstall failed. See log.", "Uygulama silindi, yeniden yükleme başarısız. Günlüğe bakın.")
            : mobile.signature_error
            ? M("Signature mismatch. Sign with the original key. See log.",
                "İmza farklı. Önceki anahtarla imzalayın. Ayrıntılar günlükte.")
            : M("Some installs failed. See log.","Bazı yüklemeler başarısız. Günlüğe bakın.");
        return;
    }
    mobile.game = 0;
    mobile.success_until = plat_now_us() + 3000000;
}

static void mobile_toast(void) {
    if (plat_now_us() >= mobile.success_until) return;
    const char *label = M("Installed successfully on all selected devices.",
                          "Seçilen tüm cihazlara başarıyla yüklendi.");
    if (batch.report[0]) label = batch.report;
    int w = tw(ui_bold, 14, label) + R(36), h = R(40);
    int x = (gfx_w - w) / 2, y = gfx_h - R(46) - h;
    if (plan.review) y = gfx_h - h - R(4);
    rrect(x, y, w, h, R(10), batch.report[0] && (batch.errors || batch.skipped || !mobile.count) ? 0x86521A : 0x166445);
    text(ui_bold, 14, x + R(18), y, h, label, 0xFFFFFF);
}

static void apk_ready(void) {
    if (!sys_exists(mobile.apk)) {
        mobile.status = M("APK missing in build/android","build/android içinde APK bulunamadı");
        return;
    }
    if (mobile.action == APK_ONLY) {
        mobile.status = M("APK ready in build/android. Refresh to scan ADB.", "APK hazır (build/android). ADB için Yenile düğmesine basın.");
        log_say(&mobile.game->log, K_OK, "APK: ", mobile.apk, 0);
        return;
    }
    if (mobile.action == APK_INSTALL) { install_next(); return; }
    char dest[1400];
    join(dest, sizeof dest, mobile.folder, base_name(mobile.apk));
    if (!seq(dest, mobile.apk)) {
        if (sys_exists(dest)) {
            mobile.status = M("File exists. Choose another folder.","Dosya mevcut. Başka klasör seçin.");
            return;
        }
        usize size = 0;
        void *data = plat_read_file(mobile.apk, &size);
        int ok = data && size && plat_write_file(dest, data, size);
        if (data) plat_free(data, size + 1);
        if (!ok) { mobile.status = M("Could not save APK","APK kaydedilemedi"); return; }
    }
    mobile.status = M("APK saved","APK kaydedildi");
    sys_reveal(dest);
}

#if defined(_WIN32)
/* Windows consumes a prebuilt APK. Build tools are only relevant when that file is absent. */
typedef struct { const char *dir, *file; int found; } AndroidProbe;

static void android_version(void *ctx, const char *name, int dir) {
    AndroidProbe *probe = ctx;
    if (!dir || probe->found) return;
    char path[1400];
    join(path, sizeof path, probe->dir, name);
    join(path, sizeof path, path, probe->file);
    probe->found = sys_exists(path);
}

static int android_component(const char *sdk, const char *folder, const char *file) {
    char dir[1200];
    if (!*sdk) return 0;
    join(dir, sizeof dir, sdk, folder);
    AndroidProbe probe = {dir, file, 0};
    sys_list(dir, android_version, &probe);
    return probe.found;
}

static int android_file(const char *dir, const char *file) {
    char path[1400];
    if (!*dir) return 0;
    join(path, sizeof path, dir, file);
    return sys_exists(path);
}

static void missing_apk(void) {
    static char msg[4096];
    char home[1024], sdk[1200], local[1024], ndk[1024], java[1024];
    scpy(msg, sizeof msg, M("Click Build APK first. Expected file:\n",
                            "Önce APK Derle düğmesine basın. Beklenen dosya:\n"));
    scat(msg, sizeof msg, mobile.apk);
    scat(msg, sizeof msg, M("\n\nIf the build used another name, copy the APK to this path.",
                            "\n\nDerleme farklı bir ad kullandıysa APK’yı bu yola kopyalayın."));
    env_path(L"LOCALAPPDATA", local, sizeof local);
    env_path(L"ANDROID_HOME", sdk, sizeof sdk);
    if (!android_file(sdk, "build-tools")) env_path(L"ANDROID_SDK_ROOT", sdk, sizeof sdk);
    if (!android_file(sdk, "build-tools")) join(sdk, sizeof sdk, local, "Android/Sdk");

    char missing[512] = "";
    if (!android_component(sdk, "platforms", "android.jar")) scat(missing, sizeof missing, "\n- Android SDK Platform");
    if (!android_component(sdk, "build-tools", "aapt2.exe") ||
        !android_component(sdk, "build-tools", "lib/apksigner.jar") ||
        !android_component(sdk, "build-tools", "lib/d8.jar") ||
        !android_component(sdk, "build-tools", "zipalign.exe"))
        scat(missing, sizeof missing, "\n- Android SDK Build-Tools");
    const char *clang = "toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe";
    if (!android_file(env_path(L"ANDROID_NDK_HOME", ndk, sizeof ndk), clang) &&
        !android_file(env_path(L"ANDROID_NDK_ROOT", ndk, sizeof ndk), clang) &&
        !android_component(sdk, "ndk", clang))
        scat(missing, sizeof missing, "\n- Android NDK");
    if (!android_file(env_path(L"JAVA_HOME", java, sizeof java), "bin/javac.exe") &&
        !android_component(sys_home(), "Android/jdk", "bin/javac.exe"))
        scat(missing, sizeof missing, "\n- JDK (JAVA_HOME)");
    if (!android_file(env_path(L"ProgramFiles", home, sizeof home), "Git/bin/bash.exe") &&
        !android_file(local, "Programs/Git/bin/bash.exe"))
        scat(missing, sizeof missing, "\n- Git Bash");
    if (missing[0]) {
        scat(msg, sizeof msg, M("\n\nBuild tools not found in standard locations:",
                                "\n\nStandart konumlarda bulunamayan derleme araçları:"));
        scat(msg, sizeof msg, missing);
    }
    mobile.status = M("APK missing. See log for path.", "APK eksik. Dosya yolu günlükte.");
    log_say(&mobile.game->log, K_FAIL, mobile.status, " ", mobile.apk);
    sys_android_warning(msg);
}
#endif

static void mobile_start(int action) {
    Project *p = mobile.game;
    join(mobile.apk, sizeof mobile.apk, p->out, "android");
    join(mobile.apk, sizeof mobile.apk, mobile.apk, p->name);
    scat(mobile.apk, sizeof mobile.apk, ".apk");
#if defined(_WIN32)
    if (action < APK_ONLY && !sys_exists(mobile.apk)) { missing_apk(); return; }
#endif
    if (action == APK_SAVE && !sys_pick_folder(M("Save APK to","APK kayıt klasörü"), mobile.folder, sizeof mobile.folder)) return;
    mobile.action = action;
    if (action == APK_VERSION) mobile.read_started = plat_now_us();
#if defined(__APPLE__)                               /* by the environment: a game's script may refuse the option */
    const char *probe = action == APK_VERSION ? "TOUGH_VERSION_ONLY=1" : 0;
#else
    const char *probe = action == APK_VERSION ? "--tough-version" : 0;
#endif
    mobile.next = mobile.failed = mobile.used = mobile.signature_error = mobile.removed_error = 0;
    if (action == APK_INSTALL) for (int i = 0; i < mobile.count; i++) mobile.devices[i].result = 0;
#if defined(__APPLE__)
    char script[1200];
    join(script, sizeof script, root, "build.sh");
    const char *ask = probe ? probe : "TOUGH_VERSION_ONLY=0";
    const char *own[] = {"/usr/bin/env", ask, "/bin/bash", p->own, "--target", "android", "--apk",
                         "--out", p->out, "--name", p->name, 0};
    const char *generic[] = {"/usr/bin/env", ask, "/bin/bash", script, p->src, "--target", "android", "--apk",
                             "--out", p->out, "--name", p->name, 0};
    log_say(&p->log, K_CMD, "build.sh --target android --apk", 0, 0);
    mobile.stage = APK_BUILD;
    mobile.proc = proc_start(p->own[0] ? own : generic, p->dir);
    mobile.status = !mobile.proc ? W_(T_NO_START) : probe ? M("Reading version…","Sürüm okunuyor…")
        : M("Building APK…","APK derleniyor…");
#else
    if (action < APK_ONLY) { apk_ready(); return; }
    char bash[1200], script[1200], dir[1024];
    env_path(L"ProgramFiles", dir, sizeof dir);
    join(bash, sizeof bash, dir, "Git/bin/bash.exe");
    if (!sys_exists(bash)) {
        env_path(L"LOCALAPPDATA", dir, sizeof dir);
        join(bash, sizeof bash, dir, "Programs/Git/bin/bash.exe");
    }
    if (!sys_exists(bash)) {
        mobile.status = M("Install Git for Windows (Git Bash).", "Git for Windows (Git Bash) kurun.");
        return;
    }
    join(script, sizeof script, root, "tools/launcher/build-apk.sh");
    if (!sys_exists(script)) {
        mobile.status = M("Missing build-apk.sh. Update Tough.", "build-apk.sh eksik. Tough sürümünü güncelleyin.");
        return;
    }
    const char *args[] = {bash, "--login", "-o", "igncr", script, root, p->src, p->out,
                          p->name, p->example ? "example" : "project", probe, 0};
    if (batch.active) scpy(plan.bash, sizeof plan.bash, bash);
    mobile.stage = APK_BUILD;
    log_say(&p->log, K_CMD, probe ? "Version: " : "Build APK: ", p->name, 0);
    mobile.proc = proc_start(args, p->dir);
    mobile.status = !mobile.proc ? W_(T_NO_START) : probe ? M("Reading version…","Sürüm okunuyor…")
        : M("Building APK…", "APK derleniyor…");
#endif
}

/* Only accept the package identified by Android in a signature mismatch. Never infer it
 * from the project name, or offer to erase data for other install failures. */
static void install_line(const char *line) {
    const char *prefix = "Failure [INSTALL_FAILED_UPDATE_INCOMPATIBLE: Existing package ";
    while (*line && !starts(line, prefix)) line++;
    if (!*line) return;
    line += str_len(prefix);
    int n = 0, first = 1, dots = 0;
    while (line[n] && line[n] != ' ') {
        char c = line[n++];
        if (n >= 256) return;
        if (c == '.' && !first) { first = 1; dots++; continue; }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (!first && ((c >= '0' && c <= '9') || c == '_'))) first = 0;
        else return;
    }
    if (!dots || first || !starts(line + n, " signatures do not match newer version")) return;
    mem_copy(mobile.package, line, n);
    mobile.package[n] = 0;
}

#include "batch.h"
#include "versions.h"

static void mobile_read(void) {
    char buf[8192];
    int n;
    while ((n = proc_read(mobile.proc, buf, sizeof buf)) > 0) {
        if (!wifi.open && (!versions_open || mobile.stage == APK_BUILD)) log_write(&mobile.game->log, buf, n);
        if (mobile.stage == APK_BUILD && !batch.active && !versions_open) continue;
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                mobile.line[mobile.used] = 0;
                if (wifi.open) {
                    if (starts(mobile.line,"Successfully paired") || starts(mobile.line,"connected to ") ||
                        starts(mobile.line,"already connected to ")) wifi.success = 1;
                } else if (mobile.stage == USB_SCAN) usb_device(mobile.line);
                else if (versions_open) versions_line(mobile.line);
                else if (batch.active) batch_line(mobile.line);
                else if (mobile.stage == USB_INSTALL) install_line(mobile.line);
                mobile.used = 0;
            } else if (buf[i] != '\r' && mobile.used < 4095) mobile.line[mobile.used++] = buf[i];
        }
    }
}

static void finish_install(int failed) {
    if (mobile.stage == USB_CONFIRM) mobile.stage = USB_INSTALL;
    if (failed && mobile.stage == USB_RETRY) mobile.removed_error = 1;
    mobile.devices[mobile.next - 1].result = failed ? -1 : 2;
    mobile.failed += failed;
    install_next();
}

static void replace_step(int stage) {
    UsbDevice *d = &mobile.devices[mobile.next - 1];
    int remove = stage == USB_REMOVE;
    mobile.stage = stage;
    mobile.used = 0;
    if (!sys_exists(mobile.apk)) {
        log_say(&mobile.game->log, K_FAIL, "APK missing: ", mobile.apk, 0);
        finish_install(1);
        return;
    }
    const char *args[] = {mobile.adb, "-s", d->serial, remove ? "uninstall" : "install",
                          remove ? mobile.package : mobile.apk, 0};
    log_say(&mobile.game->log, K_CMD, remove ? "adb uninstall: " : "adb install: ", d->serial, 0);
    mobile.status = remove ? M("Removing old app…","Eski uygulama siliniyor…")
                           : M("Reinstalling…","Yeniden yükleniyor…");
    mobile.proc = proc_start(args, mobile.game->dir);
    if (!mobile.proc) finish_install(1);
}

/* Project scripts can prepare assets before reporting a version. A stalled
 * reader must not block every later game. Never time out a build or install. */
static int version_timeout(i64 elapsed) {
    if (!batch.active && !versions_open) return 0;
    if (mobile.stage == APK_BUILD) return mobile.action == APK_VERSION && elapsed >= 90000000;
    return (mobile.stage == USB_SCAN || mobile.stage == BATCH_QUERY ||
            mobile.stage == VERSION_LIST || mobile.stage == VERSION_INFO) && elapsed >= 30000000;
}

static void mobile_tick(void) {
    if (!mobile.proc) return;
    mobile_read();
    int code;
    if (!proc_done(mobile.proc, &code)) {
        if (!version_timeout(plat_now_us() - mobile.read_started)) return;
        proc_stop(mobile.proc);
        code = 1;
        log_say(&mobile.game->log, K_FAIL, mobile.stage == APK_BUILD ?
                M("Project version timed out: ","Proje sürümü zaman aşımı: ") :
                M("ADB query timed out: ","ADB sorgusu zaman aşımı: "), mobile.game->name, 0);
    }
    mobile_read();
    log_end_part(&mobile.game->log);
    proc_free(mobile.proc);
    mobile.proc = 0;
    if (wifi.open) { wifi_done(code); return; }
    if (versions_open) { versions_done(code); return; }
    if (batch.active) { batch_done(code); return; }
    if (mobile.stage == USB_SCAN) {
        if (code) mobile.count = 0;
        mobile.status = code ? M("Check ADB / platform-tools","ADB / platform-tools kurulumunu kontrol edin")
            : mobile.count ? M("ADB devices","ADB cihazları")
            : M("Connect via USB or Wi-Fi and refresh.","USB veya Wi-Fi ile bağlanıp yenileyin.");
    } else if (mobile.stage == APK_BUILD) {
        if (code) mobile.status = M("APK build failed. See log.","APK derlenemedi. Günlüğe bakın.");
        else apk_ready();
    } else {
        if (mobile.stage == USB_INSTALL && code) {
            mobile.line[mobile.used] = 0;
            install_line(mobile.line);
            if (mobile.package[0]) {
                mobile.confirm_after = plat_now_us() + 500000;
                mobile.stage = USB_CONFIRM;
                return;
            }
        }
        if (mobile.stage == USB_REMOVE && !code) replace_step(USB_RETRY);
        else finish_install(code != 0);
    }
}

static void mobile_ui(void) {
    if (versions_open) { versions_ui(); return; }
    if (batch.active || plan.review) { batch_ui(); return; }
    int w = min64(gfx_w - R(20), R(660)), h = min64(gfx_h - R(20), R(500));
    int x = (gfx_w - w)/2, y = (gfx_h - h)/2, pad = R(16), bh = R(32);
    int left = x + pad, width = w - pad*2, bottom = y + h - pad - bh;
    int busy = mobile.proc != 0, selected = 0;
    if (drawing) {
        gfx_rect(0, 0, gfx_w, gfx_h, 0x0A0D14);
        rrect(x, y, w, h, R(14), 0x181E29);
        int end = text(ui_bold, 17, left, y + pad, bh, MOBILE_TITLE, 0xFFFFFF);
        text(ui_font, 14, end + R(12), y + pad, bh,
             fit(ui_font, 14, mobile.game->name, left + width - end - R(110)), 0x9CC2FF);
    }
    if (wifi.open) { wifi_ui(left,y,width,bottom,bh); return; }
    if (button(left+width-R(86),y+pad,R(86),bh,"Wi-Fi",B_PLAIN,!busy && mobile.stage!=USB_CONFIRM,0)) {
        mem_set(&wifi,0,sizeof wifi);
        wifi_pref(0);
        wifi.open = 1;
        mobile.status = M("Use the connection port on the main wireless screen.","Ana kablosuz ekranındaki bağlantı portunu kullanın.");
        return;
    }
    if (mobile.stage == USB_CONFIRM) {
        UsbDevice *d = &mobile.devices[mobile.next - 1];
        const char *cancel = W_(T_CANCEL);
        const char *erase = M("Delete data and reinstall","Verileri sil ve yeniden yükle");
        const char *lines[] = {
            M("Signature mismatch. Replace the installed app?", "İmzalar farklı. Uygulama yeniden yüklensin mi?"),
            mobile.package, d->serial,
            M("Uninstalling erases local app data for ALL users on this device.",
              "Bu cihazdaki TÜM kullanıcıların bu uygulamaya ait yerel verileri silinir."),
            M("Data is lost even if installation fails.", "Yükleme başarısız olsa bile veriler geri gelmez.")
        };
        int fits = bottom >= y + R(202) && width >= bw(cancel,0) + bw(erase,0) + R(8);
        for (int k = 0; k < 5; k++) {
            if (tw(ui_font, 13, lines[k]) > width) fits = 0;
            if (drawing) text(ui_font, 13, left, y + R(54 + k*28), R(26),
                              fit(ui_font, 13, lines[k], width), k >= 3 ? 0xFF9F92 : 0xFFFFFF);
        }
        if (button(left, bottom, bw(cancel,0), bh, cancel, B_PLAIN, 1, 0) ||
            (!drawing && key_hit(KEY_ESC))) {
            mobile.signature_error = 1;
            finish_install(1);
            return;
        }
        if (!fits && drawing) text(ui_font, 13, left + bw(cancel,0) + R(8), bottom, bh,
            M("Enlarge window for details", "Ayrıntılar için pencereyi büyütün"), 0xFF9F92);
        if (fits && button(left + width - bw(erase,0), bottom, bw(erase,0), bh, erase, B_DANGER, plat_now_us() >= mobile.confirm_after, 0))
            replace_step(USB_REMOVE);
        return;
    }
    const char *ops[] = {M("All","Tümünü seç"), M("None","Seçimi temizle"), M("Invert","Tersini seç"), W_(T_REFRESH)};
    int bx = left;
    for (int k = 0; k < 4; k++) {
        int b = bw(ops[k], 0);
        if (button(bx, y + R(58), b, bh, ops[k], B_PLAIN, !busy && (mobile.count || k == 3), 0)) {
            if (k == 3) { usb_scan(); return; }
            for (int i = 0; i < mobile.count; i++) {
                UsbDevice *d = &mobile.devices[i];
                d->selected = k == 2 ? !d->selected : k == 0;
            }
        }
        bx += b + R(6);
    }
    int apk_w = bw(APK_LABEL, 0);
    if (bx + apk_w <= left + width &&
        button(left + width - apk_w, y + R(58), apk_w, bh, APK_LABEL, B_PLAIN, !busy, 0)) {
        mobile_start(APK_ONLY);
        return;
    }
    int top = y + R(100), step = R(40), rows = max64(0, (bottom - R(38) - top)/step);
    if (!drawing) mobile.first = max64(0, min64(mobile.count - rows, mobile.first - wheel));
    for (int i = 0; i < mobile.count; i++) {
        UsbDevice *d = &mobile.devices[i];
        int ry = top + (i - mobile.first)*step;
        if (i >= mobile.first && i < mobile.first + rows) {
            char label[512];
            scpy(label, sizeof label, d->selected ? "[x]   " : "[ ]   ");
            if (wifi_serial(d->serial)) scat(label,sizeof label,"Wi-Fi   ");
            scat(label, sizeof label, d->model);
            scat(label, sizeof label, "   ");
            scat(label, sizeof label, d->serial);
            if (d->result) scat(label, sizeof label, d->result < 0 ? M("   Failed","   Hata") :
                d->result == 1 ? "   …" : M("   Installed","   Yüklendi"));
            if (button(left, ry, width - R(8), bh, fit(ui_font, 13, label, width - R(32)),
                       d->result < 0 ? B_DANGER : d->selected ? B_ON : B_PLAIN, 1, 0) && !busy)
                d->selected = !d->selected;
        }
        selected += d->selected;
    }
    if (drawing) {
        if (mobile.count > rows && rows)
            gfx_rect(left + width - R(4), top + step*rows*mobile.first/mobile.count,
                     R(3), max64(2,step*rows*rows/mobile.count), 0x6789B9);
        char info[512];
        scpy(info, sizeof info, str_int(selected));
        scat(info, sizeof info, "/");
        scat(info, sizeof info, str_int(mobile.count));
        scat(info, sizeof info, "    ");
        scat(info, sizeof info, mobile.status);
        text(ui_font, 13, left, bottom - R(38), bh, fit(ui_font, 13, info, width), 0xD2DCEC);
    }
    const char *install = M("Install selected","Seçilenlere yükle"), *save = M("Download APK","APK indir");
    const char *close = busy ? W_(T_CANCEL) : M("Close","Kapat");
    if (button(left, bottom, bw(install,0), bh, install, B_PRIMARY, selected && !busy, 0)) mobile_start(APK_INSTALL);
    if (button(left + bw(install,0) + R(8), bottom, bw(save,0), bh, save, B_PLAIN, !busy, 0)) mobile_start(APK_SAVE);
    if (busy && (mobile.stage == USB_REMOVE || mobile.stage == USB_RETRY)) return;
    if (button(left + width - bw(close,0), bottom, bw(close,0), bh, close, B_PLAIN, 1, 0) ||
        (!drawing && key_hit(KEY_ESC))) {
        if (mobile.proc) { proc_stop(mobile.proc); proc_free(mobile.proc); mobile.proc = 0; }
        mobile.game = 0;
    }
}
