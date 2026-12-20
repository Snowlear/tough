/* Included by launcher.c. One foreground dialog owns the project and runs one child at a time. */
#define M(en,tr) (words == words_tr ? (tr) : (en))
#define MOBILE_TITLE M("Install via ADB","ADB ile mobile yükle")
typedef struct {
    char serial[256], model[128];
    int selected, result;
} UsbDevice;

enum { USB_SCAN, APK_BUILD, USB_INSTALL };
static struct {
    i64 success_until;
    Project *game;
    Proc *proc;
    int stage, count, first, next, failed, download, used;
    UsbDevice devices[256];
    char adb[1200], apk[1400], folder[1100], line[4096];
    const char *status;
} mobile;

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
    if (!*serial || !seq(usb_word(&line), "device") || starts(serial,"emulator-") ||
        has(serial,":") || has(serial,"_adb-tls-connect.") || str_len(serial) >= 256) return;
#if defined(__APPLE__)
    if (!has(line, "usb:")) return;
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
    mobile.success_until = 0;
    find_adb();
    mobile.count = mobile.first = mobile.used = 0;
    mobile.stage = USB_SCAN;
    const char *args[] = {mobile.adb, "devices", "-l", 0};
    mobile.proc = proc_start(args, mobile.game->dir);
    mobile.status = mobile.proc ? M("Scanning USB…","USB taranıyor…") : M("ADB unavailable","ADB bulunamadı");
}

static void install_next(void) {
    while (mobile.next < mobile.count) {
        UsbDevice *d = &mobile.devices[mobile.next++];
        if (!d->selected) continue;
        const char *args[] = {mobile.adb, "-s", d->serial, "install", "-r", mobile.apk, 0};
        log_say(&mobile.game->log, K_CMD, "adb install: ", d->serial, 0);
        mobile.stage = USB_INSTALL;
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
        mobile.status = M("Some installs failed. See log.","Bazı yüklemeler başarısız. Günlüğe bakın.");
        return;
    }
    mobile.game = 0;
    mobile.success_until = plat_now_us() + 3000000;
}

static void mobile_toast(void) {
    if (plat_now_us() >= mobile.success_until) return;
    const char *label = M("Installed successfully on all selected devices.",
                          "Seçilen tüm cihazlara başarıyla yüklendi.");
    int w = tw(ui_bold, 14, label) + R(36), h = R(40);
    int x = (gfx_w - w) / 2, y = gfx_h - R(46) - h;
    rrect(x, y, w, h, R(10), 0x166445);
    text(ui_bold, 14, x + R(18), y, h, label, 0xFFFFFF);
}

static void apk_ready(void) {
    if (!sys_exists(mobile.apk)) {
        mobile.status = M("APK missing in build/android","build/android içinde APK bulunamadı");
        return;
    }
    if (!mobile.download) { install_next(); return; }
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

static void mobile_start(int download) {
    Project *p = mobile.game;
    if (download && !sys_pick_folder(M("Save APK to","APK kayıt klasörü"), mobile.folder, sizeof mobile.folder)) return;
    mobile.download = download;
    mobile.next = mobile.failed = mobile.used = 0;
    if (!download) for (int i = 0; i < mobile.count; i++) mobile.devices[i].result = 0;
    join(mobile.apk, sizeof mobile.apk, p->out, "android");
    join(mobile.apk, sizeof mobile.apk, mobile.apk, p->name);
    scat(mobile.apk, sizeof mobile.apk, ".apk");
#if defined(__APPLE__)
    char script[1200];
    join(script, sizeof script, root, "build.sh");
    const char *own[] = {"/bin/bash", p->own, "--target", "android", "--apk",
                         "--out", p->out, "--name", p->name, 0};
    const char *generic[] = {"/bin/bash", script, p->src, "--target", "android", "--apk",
                             "--out", p->out, "--name", p->name, 0};
    log_say(&p->log, K_CMD, "build.sh --target android --apk", 0, 0);
    mobile.stage = APK_BUILD;
    mobile.proc = proc_start(p->own[0] ? own : generic, p->dir);
    mobile.status = mobile.proc ? M("Building APK…","APK derleniyor…") : W_(T_NO_START);
#else
    apk_ready();
#endif
}

static void mobile_read(void) {
    char buf[8192];
    int n;
    while ((n = proc_read(mobile.proc, buf, sizeof buf)) > 0) {
        log_write(&mobile.game->log, buf, n);
        if (mobile.stage != USB_SCAN) continue;
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                mobile.line[mobile.used] = 0;
                usb_device(mobile.line);
                mobile.used = 0;
            } else if (buf[i] != '\r' && mobile.used < 4095) mobile.line[mobile.used++] = buf[i];
        }
    }
}

static void mobile_tick(void) {
    if (!mobile.proc) return;
    mobile_read();
    int code;
    if (!proc_done(mobile.proc, &code)) return;
    mobile_read();
    log_end_part(&mobile.game->log);
    proc_free(mobile.proc);
    mobile.proc = 0;
    if (mobile.stage == USB_SCAN) {
        if (code) mobile.count = 0;
        mobile.status = code ? M("Check ADB / platform-tools","ADB / platform-tools kurulumunu kontrol edin")
            : mobile.count ? M("USB devices","USB cihazları")
            : M("Enable USB debugging, authorize this computer and refresh.","USB hata ayıklamayı açın, bilgisayara izin verip yenileyin.");
    } else if (mobile.stage == APK_BUILD) {
        if (code) mobile.status = M("APK build failed. See log.","APK derlenemedi. Günlüğe bakın.");
        else apk_ready();
    } else {
        mobile.devices[mobile.next - 1].result = code ? -1 : 2;
        mobile.failed += code != 0;
        install_next();
    }
}

static void mobile_ui(void) {
    int w = min64(gfx_w - R(20), R(660)), h = min64(gfx_h - R(20), R(500));
    int x = (gfx_w - w)/2, y = (gfx_h - h)/2, pad = R(16), bh = R(32);
    int left = x + pad, width = w - pad*2, bottom = y + h - pad - bh;
    int busy = mobile.proc != 0, selected = 0;
    if (drawing) {
        gfx_rect(0, 0, gfx_w, gfx_h, 0x0A0D14);
        rrect(x, y, w, h, R(14), 0x181E29);
        int end = text(ui_bold, 17, left, y + pad, bh, MOBILE_TITLE, 0xFFFFFF);
        text(ui_font, 14, end + R(12), y + pad, bh,
             fit(ui_font, 14, mobile.game->name, left + width - end - R(12)), 0x9CC2FF);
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
    int top = y + R(100), step = R(40), rows = max64(0, (bottom - R(38) - top)/step);
    if (!drawing) mobile.first = max64(0, min64(mobile.count - rows, mobile.first - wheel));
    for (int i = 0; i < mobile.count; i++) {
        UsbDevice *d = &mobile.devices[i];
        int ry = top + (i - mobile.first)*step;
        if (i >= mobile.first && i < mobile.first + rows) {
            char label[512];
            scpy(label, sizeof label, d->selected ? "[x]   " : "[ ]   ");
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
    if (button(left, bottom, bw(install,0), bh, install, B_PRIMARY, selected && !busy, 0)) mobile_start(0);
    if (button(left + bw(install,0) + R(8), bottom, bw(save,0), bh, save, B_PLAIN, !busy, 0)) mobile_start(1);
    if (button(left + width - bw(close,0), bottom, bw(close,0), bh, close, B_PLAIN, 1, 0) ||
        (!drawing && key_hit(KEY_ESC))) {
        if (mobile.proc) { proc_stop(mobile.proc); proc_free(mobile.proc); mobile.proc = 0; }
        mobile.game = 0;
    }
}
