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
    int absent = 0;
    for (int i = nexamples; i < nproj; i++)
        for (int j = 0; j < mobile.count; j++) absent += plan.games[i].state[j] == ABSENT;
    batch_stat(M(" · Not installed ", " · Oyun yok "), absent);
    batch_stat(M(" · Skipped ", " · Atlandı "), batch.skipped);
    batch_stat(M(" · Errors ", " · Hata "), batch.errors);
    mobile.success_until = plat_now_us() + 8000000;
}

static void batch_start(void) {
    plan.installing = plan.first = plan.review = plan.progress = 0;
    plan.focus = -1;
    plan.started = plat_now_us();
    for (int i = nexamples; i < nproj; i++) {
        plan.games[i].built = plan.games[i].known = 0;
        plan.games[i].version = -1;
        for (int j = 0; j < 256; j++) {
            plan.games[i].state[j] = WAITING;
            plan.games[i].installed[j] = -2;
            plan.games[i].wanted[j] = 0;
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

/* "<package> <version code> <rest>", as the engine's Android script says it; the rest is left in *line */
static int batch_id(char **line) {
    char *id = usb_word(line);
    char *version = usb_word(line);
    if (!*id || str_len(id) >= sizeof mobile.package) return 0;
    for (char *p = id; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '.' || *p == '_')) return 0;
    scpy(mobile.package, sizeof mobile.package, id);
    batch.local = batch_version(version);
    return 1;
}

static void batch_line(char *line) {
    if (mobile.stage == APK_BUILD && starts(line, "TOUGH_PROGRESS ")) {
        line += 15;
        i64 pct = batch_version(usb_word(&line));
        if (pct >= 0 && pct < 100) plan.progress = (int)pct;
        scpy(plan.detail, sizeof plan.detail, line);
    } else if (mobile.stage == APK_BUILD && starts(line, "TOUGH_APK ")) {
        line += 10;
        i64 was = batch.local;
        if (batch_id(&line) && !seq(line, base_name(mobile.apk))) batch.local = was;   /* another file's */
    } else if (mobile.stage == APK_BUILD && mobile.action == APK_VERSION && starts(line, "TOUGH_VERSION ")) {
        line += 14;
        batch_id(&line);
    } else if (mobile.stage == BATCH_QUERY) {
        while (*line == ' ' || *line == '\t') line++;
        if (starts(line,"Error") || starts(line,"adb:") || (!starts(line,"package:") && has(line,"Exception"))) {
            batch.installed = -1;
            return;
        }
        if (!starts(line,"package:") || batch.installed == -1) return;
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
    mobile.read_started = plan.started;
    mobile.used = batch.denied = batch.success = 0;
    batch.installed = -2; /* no exact package match */
    mobile.status = install ? M("Sending APK", "APK aktarılıyor") : M("Checking version", "Sürüm kontrol ediliyor");
    log_say(&mobile.game->log, K_CMD, mobile.status, " ", serial);
    mobile.proc = proc_start(install ? update : query, mobile.game->dir);
    return mobile.proc != 0;
}

/* The phones are asked first: every project's package and version are read (nothing is compiled), then looked up on
 * every device. Only then is a game built, once, and only if a device has an older one or its Install was pressed. */
static void batch_next_update(void) {
    plan.installing = 1;
    for (batch.project = nexamples; batch.project < nproj; batch.project++) {
        BatchGame *g = &plan.games[batch.project];
        for (batch.device = 0; batch.device < mobile.count; batch.device++) {
            if (g->state[batch.device] != QUEUED) continue;
            mobile.game = proj[batch.project];
            if (!g->built) {
                batch.local = -1;
                plan.progress = 0;
                plan.started = plat_now_us();
                plan.detail[0] = 0;
                mobile_start(APK_ONLY);
                if (mobile.proc) return;
                g->built = -1;
                log_say(&mobile.game->log, K_FAIL, mobile.status, 0, 0);
            }
            if (g->built > 0) {
                scpy(mobile.apk, sizeof mobile.apk, g->apk);
                scpy(mobile.package, sizeof mobile.package, g->package);
                batch.local = g->version;
                /* Check again after the build in case the game was removed or updated meanwhile. */
                if (batch_adb(0)) return;
            }
            g->state[batch.device] = FAILED;
            batch.errors++;
        }
    }
    batch.project = nexamples;
    batch.device = 0;
    batch_finish("ADB");
    plan.review = 1;
    mobile.game = proj[nexamples];
}

/* the row's Install button: this game on this device, now or after what is under way */
static void batch_want(int p, int d) {
    BatchGame *g = &plan.games[p];
    g->state[d] = QUEUED;
    g->wanted[d] = 1;
    if (g->built < 0) g->built = 0;
    if (batch.active) return;
    plan.review = 0;
    plan.focus = -1;
    batch.report[0] = 0;
    mobile.success_until = 0;
    batch.active = 1;
    batch_next_update();
}

/* the next project's package and version; after the last one, the lookups */
static void batch_next_version(void) {
    for (; batch.project < nproj; batch.project++) {
        batch.local = -1;
        mobile.game = proj[batch.project];
        plan.started = plat_now_us();
        mobile_start(APK_VERSION);
        if (mobile.proc) return;
        plan.games[batch.project].known = -1;
        batch.errors++;
        log_say(&mobile.game->log, K_FAIL, mobile.status, 0, 0);
    }
    batch.project = nexamples;
    batch.device = 0;
}

static void batch_next_query(void) {
    for (; batch.device < mobile.count; batch.device++, batch.project = nexamples)
        for (; batch.project < nproj; batch.project++) {
            BatchGame *g = &plan.games[batch.project];
            if (g->known < 0) { g->state[batch.device] = FAILED; continue; }
            mobile.game = proj[batch.project];
            scpy(mobile.package, sizeof mobile.package, g->package);
            batch.local = g->version;
            if (batch_adb(0)) return;
            g->state[batch.device] = FAILED;
            batch.errors++;
        }
    batch_next_update();
}

static int batch_query_state(i64 installed, i64 local, int wanted) {
    if (installed == -1) return FAILED;
    if (installed >= local) return CURRENT;
    if (installed < 0 && !wanted) return ABSENT;
    return QUEUED;
}

static void batch_done(int code) {
    BatchGame *g = &plan.games[batch.project];
    mobile.line[mobile.used] = 0;
    if (mobile.used) {
        if (mobile.stage == USB_SCAN) usb_device(mobile.line);
        else batch_line(mobile.line);
    }
    mobile.used = 0;
    if (mobile.stage == USB_SCAN) {
        if (code || !mobile.count) {
            if (code) batch.errors++;
            batch_finish(code ? M("ADB failed", "ADB hatası") : M("No device", "Cihaz yok"));
            return;
        }
        batch_next_version();
        if (!mobile.proc) batch_next_query();
        return;
    }
    if (mobile.stage == APK_BUILD && mobile.action == APK_VERSION) {
        g->known = code || batch.local < 0 ? -1 : 1;
        if (g->known > 0) {
            g->version = batch.local;
            scpy(g->package, sizeof g->package, mobile.package);
        } else {
            batch.errors++;
            log_say(&mobile.game->log, K_FAIL, "Cannot read the Android version: ", mobile.game->name, 0);
        }
        batch.project++;
        batch_next_version();
        if (!mobile.proc) batch_next_query();
        return;
    }
    if (mobile.stage == APK_BUILD) {
        if (code || batch.local < 0 || !sys_exists(mobile.apk)) {
            g->built = -1;
            batch.errors++;
            for (int d = 0; d < mobile.count; d++) if (g->state[d] == QUEUED) g->state[d] = FAILED;
            log_say(&mobile.game->log, K_FAIL, "Missing or invalid build: ", mobile.apk, 0);
        } else {
            g->built = 1;
            g->version = batch.local;
            scpy(g->apk, sizeof g->apk, mobile.apk);
            scpy(g->package, sizeof g->package, mobile.package);
        }
        batch_next_update();
        return;
    }
    u8 *state = &g->state[batch.device];
    if (mobile.stage == BATCH_INSTALL) {
        if (batch.denied) { *state = SKIPPED; batch.skipped++; }
        else if (code || !batch.success) { *state = FAILED; batch.errors++; }
        else { *state = UPDATED; batch.updated++; g->installed[batch.device] = g->version; }
        batch_next_update();
        return;
    }
    if (code) batch.installed = -1;
    g->installed[batch.device] = batch.installed;
    *state = batch_query_state(batch.installed, batch.local, g->wanted[batch.device]);
    if (*state == FAILED) batch.errors++;
    else if (*state == CURRENT) batch.current++;
    else if (*state == QUEUED && plan.installing) {
        if (batch_adb(1)) return;
        *state = FAILED;
        batch.errors++;
    }
    if (plan.installing) { batch_next_update(); return; }
    batch.project++;
    batch_next_query();
}

/* Each device/game pair has these checkpoints: version read, lookup, build, stream and commit.
 * A terminal result resolves all remaining work for that pair. */
static int batch_percent(int p, int d) {
    BatchGame *g = &plan.games[p];
    if (g->state[d] > QUEUED) return 100;
    if (g->state[d] == WAITING) return g->known ? 10 : 0;
    if (!g->built)
        return batch.active && plan.installing && p == batch.project ? 20 + plan.progress * 3 / 10 : 20;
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
    const char *get = M("Install","Yükle");
    int gw = bw(get,0), gx = left+width-R(18)-gw;
    if (!drawing) {
        for (int i = plan.first; i < total && i < plan.first+rows; i++) {
            int p = nexamples+i%games, d = i/games;
            if (plan.games[p].state[d] == ABSENT &&
                button(gx,top+(i-plan.first)*step+R(12),gw,R(32),get,B_PRIMARY,1,0)) { batch_want(p,d); return; }
        }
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
                if (mobile.stage != APK_BUILD && batch.device < mobile.count) {
                    scat(s,sizeof s,mobile.devices[batch.device].serial); scat(s,sizeof s,"   /   ");
                }
            }
            scat(s,sizeof s,mobile.status);
            int building = mobile.stage == APK_BUILD && mobile.action != APK_VERSION;
            if (building || mobile.stage == BATCH_INSTALL) {
                int value = plan.progress;
                if (mobile.stage == BATCH_INSTALL && value == 100)
                    scat(s,sizeof s,M("  · Transfer","  · Aktarım"));
                scat(s,sizeof s,"  "); scat(s,sizeof s,str_int(value)); scat(s,sizeof s,"%");
                batch_bar(left+R(12),y+R(135),width-R(24),value,0x65CFCA);
            }
            if (building) { scat(s,sizeof s,"   "); scat(s,sizeof s,plan.detail); }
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
                (mobile.stage == APK_BUILD ? state <= QUEUED : d == batch.device);
            const char *labels[] = {M("Waiting","Bekliyor"),M("Will update","Güncellenecek"),
                M("Not installed","Oyun yok"),M("Current","Güncel"),M("Updated","Güncellendi"),
                M("Skipped","Atlandı"),M("Failed","Hata")};
            const char *label = active ? mobile.status :
                state == FAILED && g->known < 0 ? M("Version unreadable","Sürüm okunamadı") :
                state == FAILED && g->installed[d] == -1 ? M("ADB read failed","ADB okuma hatası") :
                state == FAILED && g->built < 0 ? M("Build failed","Derleme hatası") :
                state == QUEUED && g->wanted[d] ? M("Will install","Yüklenecek") :
                state == UPDATED && g->wanted[d] ? M("Installed","Yüklendi") :
                state == CURRENT && g->installed[d] > g->version ? M("Device newer","Cihaz daha yeni") : labels[state];
            u32 color = state == FAILED ? 0xFF9689 : active ? 0x8BBFFF :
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
            if (g->known > 0) scat(s,sizeof s,str_int(g->version));
            text(ui_font,12,b,ry+R(28),R(21),fit(ui_font,12,s,c-b-R(8)),0xA6B9D1);
            if (state == ABSENT) {                   /* nothing is built for it until this is pressed */
                text(ui_bold,14,c,ry,step-R(4),fit(ui_bold,14,label,gx-c-R(8)),0xF0BE70);
                button(gx,ry+R(12),gw,R(32),get,B_PRIMARY,1,0);
                continue;
            }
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
