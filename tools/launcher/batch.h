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
    plan.installing = plan.first = plan.review = plan.progress = 0;
    plan.focus = -1;
    plan.started = plat_now_us();
    for (int i = nexamples; i < nproj; i++) {
        plan.games[i].built = 0;
        for (int j = 0; j < 256; j++) {
            plan.games[i].state[j] = WAITING;
            plan.games[i].installed[j] = -2;
        }
    }
    batch.active = 1;
    batch.project = nexamples;
    batch.device = batch.updated = batch.current = batch.skipped = batch.errors = 0;
    mobile.game = proj[batch.project];
    usb_scan();
    if (mobile.proc) mobile.status = M("Scanning ADB devices", "ADB cihazları aranıyor");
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
    if (mobile.stage == APK_BUILD && starts(line, "TOUGH_PROGRESS ")) {
        line += 15;
        i64 pct = batch_version(usb_word(&line));
        if (pct >= 0 && pct < 100) plan.progress = (int)pct;
        scpy(plan.detail, sizeof plan.detail, line);
    } else if (mobile.stage == APK_BUILD && starts(line, "TOUGH_APK ")) {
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
        if (starts(line, "TOUGH_SENT ")) {
            i64 pct = batch_version(line + 11);
            if (pct >= 0 && pct <= 100) plan.progress = (int)pct;
            if (pct == 100) {
                plan.started = plat_now_us();
                mobile.status = M("Waiting for Android", "Android onayı bekleniyor");
            }
        }
        if (seq(line, "Success")) batch.success = 1;
        if (has(line, "UPDATE_INCOMPATIBLE") || has(line, "VERSION_DOWNGRADE") ||
            has(line, "SHARED_USER_INCOMPATIBLE") || has(line, "signatures do not match")) batch.denied = 1;
    }
}

static int batch_adb(int install) {
    const char *serial = mobile.devices[batch.device].serial;
    const char *query[] = {mobile.adb, "-s", serial, "shell", "pm", "list", "packages",
                           "--user", "current", "--show-versioncode", mobile.package, 0};
    char script[1400];
    join(script, sizeof script, root, "tools/launcher/stream-apk.sh");
    const char *update[] = {
#if defined(_WIN32)
        plan.bash, "--login", "-o", "igncr",
#else
        "/bin/bash",
#endif
        script, mobile.adb, serial, mobile.apk, 0};
    plan.started = plat_now_us();
    plan.progress = 0;
    mobile.stage = install ? BATCH_INSTALL : BATCH_QUERY;
    mobile.used = batch.denied = batch.success = 0;
    batch.installed = -2; /* no exact package match */
    mobile.status = install ? M("Sending APK", "APK aktarılıyor") : M("Checking version", "Sürüm kontrol ediliyor");
    log_say(&mobile.game->log, K_CMD, mobile.status, " ", serial);
    mobile.proc = proc_start(install ? update : query, mobile.game->dir);
    return mobile.proc != 0;
}

static void batch_next_update(void) {
    for (; batch.project < nproj; batch.project++, batch.device = 0) {
        BatchGame *g = &plan.games[batch.project];
        for (; batch.device < mobile.count; batch.device++) {
            if (g->state[batch.device] != QUEUED) continue;
            mobile.game = proj[batch.project];
            scpy(mobile.apk, sizeof mobile.apk, g->apk);
            scpy(mobile.package, sizeof mobile.package, g->package);
            batch.local = g->version;
            /* Check again after the other builds in case the game was removed. */
            if (batch_adb(0)) return;
            g->state[batch.device] = FAILED;
            batch.errors++;
        }
    }
    batch_finish("ADB");
    plan.review = 1;
    mobile.game = proj[nexamples];
}

static void batch_done(int code) {
    BatchGame *g = &plan.games[batch.project];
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
                g->built = -1;
                batch.errors++;
                batch.device = mobile.count;
                log_say(&mobile.game->log, K_FAIL, "Missing or invalid build: ", mobile.apk, 0);
            } else {
                g->built = 1;
                g->version = batch.local;
                scpy(g->apk, sizeof g->apk, mobile.apk);
                scpy(g->package, sizeof g->package, mobile.package);
            }
        } else {
            u8 *state = &g->state[batch.device];
            if (mobile.stage == BATCH_INSTALL) {
                if (batch.denied) { *state = SKIPPED; batch.skipped++; }
                else if (code || !batch.success) { *state = FAILED; batch.errors++; }
                else { *state = UPDATED; batch.updated++; }
            } else {
                g->installed[batch.device] = batch.installed;
                if (code || batch.installed == -1) { *state = FAILED; batch.errors++; }
                else if (batch.installed >= batch.local) { *state = CURRENT; batch.current++; }
                else if (batch.installed < 0) *state = ABSENT;
                else if (!plan.installing) *state = QUEUED;
                else if (batch_adb(1)) return;
                else { *state = FAILED; batch.errors++; }
            }
            batch.device++;
            if (plan.installing) { batch_next_update(); return; }
        }
        for (; batch.device < mobile.count; batch.device++) {
            if (batch_adb(0)) return;
            g->state[batch.device] = FAILED;
            batch.errors++;
        }
        batch.project++;
    }
    for (; batch.project < nproj; batch.project++) {
        batch.device = 0;
        batch.local = -1;
        mobile.game = proj[batch.project];
        plan.progress = 0;
        plan.started = plat_now_us();
        plan.detail[0] = 0;
        mobile_start(APK_ONLY);
        if (mobile.proc) return;
        plan.games[batch.project].built = -1;
        batch.errors++;
        log_say(&mobile.game->log, K_FAIL, mobile.status, 0, 0);
    }
    plan.installing = 1;
    batch.project = nexamples;
    batch.device = 0;
    batch_next_update();
}

/* Each device/game pair has four checkpoints: build, lookup, stream and commit.
 * A terminal result resolves all remaining work for that pair. */
static int batch_percent(int p, int d) {
    BatchGame *g = &plan.games[p];
    if (g->built < 0 || g->state[d] > QUEUED) return 100;
    if (!g->built) return p == batch.project ? plan.progress / 4 : 0;
    if (g->state[d] == WAITING) return 25;
    if (mobile.stage == BATCH_INSTALL && batch.project == p && batch.device == d)
        return 50 + plan.progress / 4;
    return 50;
}

static void batch_bar(int x, int y, int w, int pct, u32 color) {
    int h = R(5), fill = w * pct / 100;
    rrect(x, y, w, h, h/2, 0x303A4D);
    if (fill >= h) rrect(x, y, fill, h, h/2, color);
}

static void batch_ui(void) {
    int w = min64(gfx_w - R(20), R(820)), h = min64(gfx_h - R(20), R(560));
    int x = (gfx_w-w)/2, y = (gfx_h-h)/2, left = x+R(20), width = w-R(40);
    int top = y+R(162), bottom = y+h-R(52), step = R(62);
    int rows = max64(0, (bottom-top)/step), games = nproj-nexamples;
    int total = mobile.stage == USB_SCAN ? 0 : games*mobile.count;
    int focus = batch.active ? batch.device*games + batch.project-nexamples : -1;
    if (!drawing) {
        if (focus != plan.focus && (focus < plan.first || focus >= plan.first+rows))
            plan.first = max64(0, focus-rows/2);
        plan.focus = focus;
        plan.first = max64(0, min64(total-rows, plan.first-wheel));
    } else {
        int sum = 0, queued = 0;
        for (int i = 0; i < total; i++) {
            int p = nexamples+i%games, d = i/games;
            sum += batch_percent(p,d);
            queued += plan.games[p].state[d] == QUEUED;
        }
        int pct = total ? sum/total : 0;
        char s[640] = "";
        gfx_rect(0,0,gfx_w,gfx_h,0x0A0D14);
        rrect(x,y,w,h,R(16),0x171E2A);
        text(ui_bold,18,left,y+R(14),R(30),plan.review ? M("ADB results","ADB sonuçları") :
             M("ADB game updates","ADB oyun güncellemeleri"),0xFFFFFF);
        scat(s,sizeof s,str_int(pct)); scat(s,sizeof s,"%");
        text(ui_bold,18,left+width-tw(ui_bold,18,s),y+R(14),R(30),s,0x86BCFF);
        batch_bar(left,y+R(53),width,pct,plan.review ? 0x54D6AC : 0x609FFF);
        scpy(s,sizeof s,str_int(mobile.count)); scat(s,sizeof s,M(" devices    /    "," cihaz    /    "));
        scat(s,sizeof s,str_int(games)); scat(s,sizeof s,M(" games    /    "," oyun    /    "));
        scat(s,sizeof s,str_int(queued)); scat(s,sizeof s,M(" pending    /    "," bekliyor    /    "));
        scat(s,sizeof s,str_int(batch.updated)); scat(s,sizeof s,M(" updated"," güncellendi"));
        text(ui_font,13,left,y+R(64),R(24),fit(ui_font,13,s,width),0xABBBD3);
        rrect(left,y+R(94),width,R(54),R(9),0x202E43);
        s[0] = 0;
        if (plan.review) scpy(s,sizeof s,batch.report);
        else {
            if (total) {
                scat(s,sizeof s,mobile.game->name); scat(s,sizeof s,"   /   ");
                if (mobile.stage != APK_BUILD) {
                    scat(s,sizeof s,mobile.devices[batch.device].serial); scat(s,sizeof s,"   /   ");
                }
            }
            scat(s,sizeof s,mobile.status);
            if (mobile.stage == APK_BUILD || mobile.stage == BATCH_INSTALL || mobile.stage == BATCH_QUERY) {
                int value = plan.progress;
                if (mobile.stage == BATCH_QUERY) value = plan.installing ? 0 : batch.device*100/mobile.count;
                if (mobile.stage == BATCH_INSTALL && value == 100)
                    scat(s,sizeof s,M("  · Transfer","  · Aktarım"));
                scat(s,sizeof s,"  "); scat(s,sizeof s,str_int(value)); scat(s,sizeof s,"%");
                batch_bar(left+R(12),y+R(135),width-R(24),value,0x65CFCA);
            }
            if (mobile.stage == APK_BUILD) { scat(s,sizeof s,"   "); scat(s,sizeof s,plan.detail); }
            scat(s,sizeof s,"   ·   "); seconds(s,sizeof s,plat_now_us()-plan.started);
        }
        text(ui_bold,13,left+R(12),y+R(94),plan.review ? R(54) : R(42),fit(ui_bold,13,s,width-R(24)),0xDAE9FF);
        if (total > rows)
            text(ui_font,12,left,bottom,R(32),M("Scroll for more devices and games","Diğer cihaz ve oyunlar için kaydırın"),0xA6B9D1);
        for (int i = plan.first; i < total && i < plan.first+rows; i++) {
            int p = nexamples+i%games, d = i/games, ry = top+(i-plan.first)*step;
            BatchGame *g = &plan.games[p];
            UsbDevice *dev = &mobile.devices[d];
            int state = g->state[d], active = batch.active && p == batch.project &&
                (mobile.stage == APK_BUILD || d == batch.device);
            const char *labels[] = {M("Waiting","Bekliyor"),M("Will update","Güncellenecek"),
                M("Not installed","Kurulu değil"),M("Current","Güncel"),M("Updated","Güncellendi"),
                M("Skipped","Atlandı"),M("Failed","Hata")};
            const char *label = g->built < 0 ? M("Build failed","Derleme hatası") :
                active ? mobile.status : labels[state];
            u32 color = g->built < 0 || state == FAILED ? 0xFF9689 : active ? 0x8BBFFF :
                state == UPDATED || state == CURRENT ? 0x5DD7AC :
                state == QUEUED || state == SKIPPED ? 0xF0BE70 : 0x98A7BC;
            if (active) rrect(left,ry,width-R(8),step-R(4),R(8),0x1C2B40);
            int a = left+R(10), b = left+width*35/100, c = left+width*63/100;
            text(ui_bold,14,a,ry+R(5),R(24),fit(ui_bold,14,*dev->model ? dev->model : "ADB",b-a-R(10)),0xE4EAF4);
            text(ui_font,12,a,ry+R(28),R(21),fit(ui_font,12,dev->serial,b-a-R(10)),0x91A4BE);
            text(ui_bold,14,b,ry+R(5),R(24),fit(ui_bold,14,proj[p]->name,c-b-R(8)),0xFFFFFF);
            s[0] = 0;
            if (g->installed[d] >= 0) {
                scat(s,sizeof s,str_int(g->installed[d]));
                scat(s,sizeof s,g->installed[d] < g->version ? " → " : " / ");
            }
            if (g->built > 0) scat(s,sizeof s,str_int(g->version));
            text(ui_font,12,b,ry+R(28),R(21),fit(ui_font,12,s,c-b-R(8)),0xA6B9D1);
            int progress = batch_percent(p,d), right = left+width-R(18);
            text(ui_bold,13,c,ry+R(5),R(24),fit(ui_bold,13,label,right-c-R(48)),color);
            scpy(s,sizeof s,str_int(progress)); scat(s,sizeof s,"%");
            text(ui_font,12,right-tw(ui_font,12,s),ry+R(5),R(24),s,color);
            batch_bar(c,ry+R(36),right-c,progress,color);
        }
        if (rows && total > rows) gfx_rect(left+width-R(3),top+step*rows*plan.first/total,
            R(3),max64(R(4),step*rows*rows/total),0x6D86AC);
    }
    const char *close = plan.review ? M("Close","Kapat") : W_(T_CANCEL);
    if (button(left+width-bw(close,0),bottom,bw(close,0),R(32),close,B_PLAIN,1,0) ||
        (!drawing && key_hit(KEY_ESC))) {
        if (mobile.proc) { proc_stop(mobile.proc); proc_free(mobile.proc); mobile.proc = 0; }
        if (batch.active) batch_finish(M("Cancelled","İptal edildi"));
        plan.review = 0;
        mobile.game = 0;
    }
}
