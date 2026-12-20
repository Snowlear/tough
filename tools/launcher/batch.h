/* Included by mobile.h. Batch installs never enter the manual remove/retry flow. */
static void batch_stat(const char *label, int count) {
    scat(batch.report, sizeof batch.report, label);
    scat(batch.report, sizeof batch.report, str_int(count));
}

static void batch_finish(const char *reason) {
    batch.active = 0;
    mobile.game = 0;
    scpy(batch.report, sizeof batch.report, reason);
    batch_stat(M(" Devices ", " Cihaz "), mobile.count);
    batch_stat(M(" · Updated ", " · Güncellendi "), batch.updated);
    batch_stat(M(" · Current ", " · Güncel "), batch.current);
    batch_stat(M(" · Skipped ", " · Atlandı "), batch.skipped);
    batch_stat(M(" · Errors ", " · Hata "), batch.errors);
    mobile.success_until = plat_now_us() + 8000000;
}

static void batch_start(void) {
    batch.active = 1;
    batch.project = nexamples;
    batch.device = batch.updated = batch.current = batch.skipped = batch.errors = 0;
    mobile.game = proj[batch.project];
    usb_scan();
    if (!mobile.proc) { batch.errors++; batch_finish(M("ADB missing", "ADB bulunamadı")); }
}

static i64 batch_version(const char *s) {
    i64 v = 0;
    if (!*s) return -1;
    while (*s) {
        if (*s < '0' || *s > '9' || v > 2147483647) return -1;
        v = v * 10 + *s++ - '0';
    }
    return v;
}

static void batch_line(char *line) {
    if (mobile.stage == APK_BUILD && starts(line, "TOUGH_APK ")) {
        line += 10;
        char *id = usb_word(&line);
        char *version = usb_word(&line);
        if (!*id || str_len(id) >= sizeof mobile.package || !seq(line, base_name(mobile.apk))) return;
        for (char *p = id; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                  (*p >= '0' && *p <= '9') || *p == '.' || *p == '_')) return;
        scpy(mobile.package, sizeof mobile.package, id);
        batch.local = batch_version(version);
    } else if (mobile.stage == BATCH_QUERY && starts(line, "package:")) {
        line += 8;
        if (!seq(usb_word(&line), mobile.package)) return;
        char *v = usb_word(&line);
        batch.installed = starts(v, "versionCode:") ? batch_version(v + 12) : -1;
    } else if (mobile.stage == BATCH_INSTALL) {
        if (seq(line, "Success")) batch.success = 1;
        if (has(line, "UPDATE_INCOMPATIBLE") || has(line, "VERSION_DOWNGRADE") ||
            has(line, "SHARED_USER_INCOMPATIBLE") || has(line, "signatures do not match")) batch.denied = 1;
    }
}

static int batch_adb(int install) {
    const char *serial = mobile.devices[batch.device].serial;
    const char *query[] = {mobile.adb, "-s", serial, "shell", "pm", "list", "packages",
                           "--user", "current", "--show-versioncode", mobile.package, 0};
    const char *update[] = {mobile.adb, "-s", serial, "install", "-r", "--user", "current", mobile.apk, 0};
    mobile.stage = install ? BATCH_INSTALL : BATCH_QUERY;
    mobile.used = batch.denied = batch.success = 0;
    batch.installed = -2; /* no exact package match */
    mobile.status = install ? M("Updating…", "Güncelleniyor…") : M("Checking versions…", "Sürümler kontrol ediliyor…");
    log_say(&mobile.game->log, K_CMD, mobile.status, " ", serial);
    mobile.proc = proc_start(install ? update : query, mobile.game->dir);
    return mobile.proc != 0;
}

static void batch_done(int code) {
    mobile.line[mobile.used] = 0;
    if (mobile.used) {
        if (mobile.stage == USB_SCAN) usb_device(mobile.line);
        else batch_line(mobile.line);
    }
    if (mobile.stage == USB_SCAN) {
        if (code || !mobile.count) {
            if (code) batch.errors++;
            batch_finish(code ? M("ADB failed", "ADB hatası") : M("No device", "Cihaz yok"));
            return;
        }
    } else {
        if (mobile.stage == APK_BUILD) {
            if (code || batch.local < 0 || !sys_exists(mobile.apk)) {
                batch.errors++;
                batch.device = mobile.count;
                log_say(&mobile.game->log, K_FAIL, "Missing or invalid build: ", mobile.apk, 0);
            }
        } else {
            if (mobile.stage == BATCH_INSTALL) {
                if (batch.denied) batch.skipped++;
                else if (code || !batch.success) batch.errors++;
                else batch.updated++;
            } else if (code || batch.installed == -1) batch.errors++;
            else if (batch.installed >= batch.local) batch.current++;
            else if (batch.installed >= 0) {
                if (batch_adb(1)) return;
                batch.errors++;
            }
            batch.device++;
        }
        for (; batch.device < mobile.count; batch.device++) {
            if (batch_adb(0)) return;
            batch.errors++;
        }
        batch.project++;
    }
    for (; batch.project < nproj; batch.project++) {
        batch.device = 0;
        batch.local = -1;
        mobile.game = proj[batch.project];
        mobile_start(APK_ONLY);
        if (mobile.proc) return;
        batch.errors++;
        log_say(&mobile.game->log, K_FAIL, mobile.status, 0, 0);
    }
    batch_finish("ADB");
}
