/* Included by mobile.h. "Update ADB games": every game on every phone, all of it at the same time. The projects'
 * versions are read together; each phone says in one answer what it has; only a game some phone has an older one of
 * (or whose Install was pressed) is built, several at once; and each phone gets a game as soon as its APK is there,
 * while the others are still being built. Nothing here is waited for: batch_tick looks in on it once a step. Never
 * enters the manual remove/retry flow. */
enum { WAITING, QUEUED, ABSENT, CURRENT, UPDATED, SKIPPED, FAILED };
enum { UNBUILT, BUILT, BUILDING };
typedef struct {
    Project *p;
    i64 version, installed[256];                     /* installed: -2 not there, -1 unreadable */
    u8 state[256], wanted[256];                      /* wanted: its Install was pressed */
    int known, built;                                /* known: 0 not yet, 1 read, -1 failed; built: -1 failed */
} BatchGame;

/* a phone, with the one adb that talks to it */
enum { LANE_IDLE, LANE_LIST, LANE_CHECK, LANE_SEND };
typedef struct {
    Proc *proc;
    int op, game, listed, used, progress, denied, success;
    i64 started, installed;
    char line[1024];
} Lane;

static struct {
    int active, open, review, first, n, games;       /* n: the phones; open: its list is in front */
    int updated, current, skipped, errors, used;
    Proc *scan;
    i64 started, told_until;
    UsbDevice devices[256];
    Lane lane[256];
    BatchGame game[MAXP];
    char report[512], line[1024];
} batch;

static int batch_open(void) { return batch.open; }
static int batch_holds(const Project *p) {
    for (int i = 0; (batch.active || batch.review) && i < batch.games; i++) if (batch.game[i].p == p) return 1;
    return 0;
}
static int batch_sends(const Project *p) {           /* its APK is on its way to a phone */
    for (int d = 0; d < batch.n; d++)
        if (batch.lane[d].proc && batch.lane[d].op != LANE_LIST && batch.game[batch.lane[d].game].p == p) return 1;
    return 0;
}

static void batch_stat(const char *label, int count) {
    scat(batch.report, sizeof batch.report, label);
    scat(batch.report, sizeof batch.report, str_int(count));
}

static void batch_finish(const char *reason) {
    batch.active = 0;
    scpy(batch.report, sizeof batch.report, reason);
    batch_stat(M(" Devices ", " Cihaz "), batch.n);
    batch_stat(M(" · Updated ", " · Güncellendi "), batch.updated);
    batch_stat(M(" · Current ", " · Güncel "), batch.current);
    int absent = 0;
    for (int i = 0; i < batch.games; i++)
        for (int d = 0; d < batch.n; d++) absent += batch.game[i].state[d] == ABSENT;
    batch_stat(M(" · Not installed ", " · Oyun yok "), absent);
    batch_stat(M(" · Skipped ", " · Atlandı "), batch.skipped);
    batch_stat(M(" · Errors ", " · Hata "), batch.errors);
    batch.told_until = plat_now_us() + 8000000;
}

static void batch_start(void) {
    mem_set(&batch, 0, sizeof batch);
    batch.active = batch.open = 1;
    batch.started = plat_now_us();
    for (int i = nexamples; i < nproj; i++) {        /* its own list: the window's may be read again meanwhile */
        BatchGame *g = &batch.game[batch.games++];
        g->p = proj[i];
        g->version = -1;
        for (int d = 0; d < 256; d++) g->installed[d] = -2;
        job_add(g->p, JOB_VERSION);
    }
    find_adb();
    const char *args[] = {mobile.adb, "devices", "-l", 0};
    batch.scan = proc_start(args, root);
    if (!batch.scan) { batch.errors++; batch.open = 0; batch_finish(M("ADB missing", "ADB bulunamadı")); }
}

/* everything it started, ended; an APK build the user asked for goes on */
static void batch_stop(void) {
    if (batch.scan) { proc_stop(batch.scan); proc_free(batch.scan); batch.scan = 0; }
    for (int d = 0; d < batch.n; d++) {
        Lane *l = &batch.lane[d];
        if (l->proc) { proc_stop(l->proc); proc_free(l->proc); l->proc = 0; }
        l->op = LANE_IDLE;
    }
    for (int i = 0; i < batch.games; i++) {
        BatchGame *g = &batch.game[i];
        if (g->p->job[JOB_APK].batch) job_stop(g->p, JOB_APK);
        if (g->built == BUILDING) g->built = UNBUILT;
    }
}

static void lane_line(Lane *l, int d, char *line) {
    if (l->op == LANE_SEND) {
        if (starts(line, "TOUGH_SENT ")) {
            i64 pct = whole_number(line + 11);
            if (pct >= 0 && pct <= 100) l->progress = (int)pct;
        }
        if (seq(line, "Success")) l->success = 1;
        if (has(line, "UPDATE_INCOMPATIBLE") || has(line, "VERSION_DOWNGRADE") ||
            has(line, "SHARED_USER_INCOMPATIBLE") || has(line, "signatures do not match")) l->denied = 1;
        return;
    }
    if (!starts(line, "package:")) return;
    line += 8;
    char *id = next_word(&line), *v = next_word(&line);
    i64 code = starts(v, "versionCode:") ? whole_number(v + 12) : -1;
    for (int i = l->op == LANE_LIST ? 0 : l->game; i < batch.games; i++) {
        BatchGame *g = &batch.game[i];
        if (g->known > 0 && seq(g->p->job[JOB_VERSION].id, id)) g->installed[d] = code;
        if (l->op != LANE_LIST) break;
    }
}

static int lane_start(int d, int op, int game) {
    Lane *l = &batch.lane[d];
    const char *serial = batch.devices[d].serial, *dir = root;
    char script[1400], apk[1400];
    l->op = op;
    l->game = game;
    l->started = plat_now_us();
    l->used = l->progress = l->denied = l->success = 0;
    if (op == LANE_LIST) {                           /* all it has, in one answer */
        const char *list[] = {mobile.adb, "-s", serial, "shell", "pm", "list", "packages",
                              "--user", "current", "--show-versioncode", 0};
        l->proc = proc_start(list, dir);
        return l->proc != 0;
    }
    Project *p = batch.game[game].p;
    const char *check[] = {mobile.adb, "-s", serial, "shell", "pm", "list", "packages",
                           "--user", "current", "--show-versioncode", p->job[JOB_VERSION].id, 0};
    if (op == LANE_CHECK) batch.game[game].installed[d] = -2;   /* no exact package match */
    join(script, sizeof script, root, "tools/launcher/stream-apk.sh");
    apk_path(p, apk, sizeof apk);
    const char *send[] = {
#if defined(_WIN32)
        bash_path(), "--login", "-o", "igncr",
#else
        "/bin/bash",
#endif
        script, mobile.adb, serial, apk, 0};
    if (op == LANE_SEND && !bash_path()) return 0;
    log_say(&p->log, K_CMD, op == LANE_SEND ? M("Sending APK", "APK aktarılıyor") : M("Checking version", "Sürüm kontrol ediliyor"), " ", serial);
    l->proc = proc_start(op == LANE_SEND ? send : check, p->dir);
    return l->proc != 0;
}

static void lane_failed(int d, int i) { batch.game[i].state[d] = FAILED; batch.errors++; }

/* what the phone has against what the project says */
static void lane_compare(int d, int i) {
    BatchGame *g = &batch.game[i];
    if (g->known < 0) g->state[d] = FAILED;          /* counted once, when its version could not be read */
    else if (g->installed[d] == -1) lane_failed(d, i);
    else if (g->installed[d] >= g->version) { g->state[d] = CURRENT; batch.current++; }
    else g->state[d] = g->installed[d] < 0 && !g->wanted[d] ? ABSENT : QUEUED;
}

static void lane_ended(int d, int code) {
    Lane *l = &batch.lane[d];
    int op = l->op;
    BatchGame *g = &batch.game[l->game];
    l->line[l->used] = 0;
    if (l->used) lane_line(l, d, l->line);
    l->used = 0;
    proc_free(l->proc);
    l->proc = 0;
    l->op = LANE_IDLE;
    if (op == LANE_LIST) {
        for (int i = 0; i < batch.games; i++) if (code) lane_failed(d, i); else lane_compare(d, i);
        return;
    }
    log_end_part(&g->p->log);
    if (op == LANE_SEND) {
        if (l->denied) { g->state[d] = SKIPPED; batch.skipped++; }
        else if (code || !l->success) lane_failed(d, l->game);
        else { g->state[d] = UPDATED; batch.updated++; g->installed[d] = g->version; }
        return;
    }
    if (code) lane_failed(d, l->game);
    else {
        lane_compare(d, l->game);
        if (g->state[d] == QUEUED && !lane_start(d, LANE_SEND, l->game)) { l->op = LANE_IDLE; lane_failed(d, l->game); }
    }
}

/* the lines of a program that ended or goes on; 1 once it ended */
static int batch_read(Proc *proc, char *line, int cap, int *used, int d, int *code) {
    char buf[4096];
    int n, done = proc_done(proc, code), total = 0;
    while ((done || total < (1 << 18)) && (n = proc_read(proc, buf, sizeof buf - 1)) > 0) {
        total += n;
        buf[n] = 0;
        Lane *l = d >= 0 ? &batch.lane[d] : 0;
        if (l && l->op != LANE_LIST && !starts(buf, "TOUGH_SENT ")) log_write(&batch.game[l->game].p->log, buf, n);
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                line[*used] = 0;
                *used = 0;
                if (l) lane_line(l, d, line);
                else if (!device_line(line, batch.devices, &batch.n, 1)) batch.skipped++;
            } else if (buf[i] != '\r' && *used < cap - 1) line[(*used)++] = buf[i];
        }
    }
    return done;
}

static void batch_tick(void) {
    if (!batch.active) return;
    int code, known = 1, open = 0;
    if (batch.scan && batch_read(batch.scan, batch.line, sizeof batch.line, &batch.used, -1, &code)) {
        batch.line[batch.used] = 0;
        if (batch.used && !device_line(batch.line, batch.devices, &batch.n, 1)) batch.skipped++;
        proc_free(batch.scan);
        batch.scan = 0;
        if (code || !batch.n) {
            if (code) batch.errors++;
            for (int i = 0; i < batch.games; i++) job_stop(batch.game[i].p, JOB_VERSION);
            batch.open = 0;
            batch_finish(code ? M("ADB failed", "ADB hatası") : M("No device", "Cihaz yok"));
            return;
        }
    }
    for (int i = 0; i < batch.games; i++) {
        BatchGame *g = &batch.game[i];
        const Job *v = &g->p->job[JOB_VERSION], *a = &g->p->job[JOB_APK];
        if (!g->known && !job_active(g->p, JOB_VERSION)) {
            g->known = v->state == JOB_OK ? 1 : -1;
            g->version = v->state == JOB_OK ? v->code : -1;
            batch.errors += g->known < 0;
        }
        known &= g->known != 0;
        if (g->built == BUILDING && !job_active(g->p, JOB_APK)) {
            int ok = a->state == JOB_OK && a->code >= 0;
            g->built = ok ? BUILT : -1;
            if (ok) g->version = a->code;            /* the script may have moved it on since */
            else batch.errors++;
        }
        for (int d = 0; d < batch.n; d++) {
            if (g->state[d] == QUEUED && g->built < 0) g->state[d] = FAILED;
            if (g->state[d] == QUEUED && g->built == UNBUILT) {
                int asked = job_active(g->p, JOB_APK);
                job_add(g->p, JOB_APK);
                if (!asked) g->p->job[JOB_APK].batch = 1;
                g->built = BUILDING;
            }
        }
    }
    for (int d = 0; d < batch.n; d++) {
        Lane *l = &batch.lane[d];
        if (l->proc && batch_read(l->proc, l->line, sizeof l->line, &l->used, d, &code)) lane_ended(d, code);
        if (!l->proc && !l->listed && known && !batch.scan) {
            l->listed = 1;
            if (!lane_start(d, LANE_LIST, 0)) for (int i = 0; i < batch.games; i++) lane_failed(d, i);
        }
        for (int i = 0; i < batch.games && l->listed && !l->proc; i++) {
            BatchGame *g = &batch.game[i];
            if (g->state[d] != QUEUED || g->built != BUILT || job_active(g->p, JOB_APK)) continue;
            /* asked again after the build, in case the game was removed or updated meanwhile */
            if (!lane_start(d, LANE_CHECK, i)) { l->op = LANE_IDLE; lane_failed(d, i); }
        }
        open |= l->proc != 0 || !l->listed;
        for (int i = 0; i < batch.games; i++) open |= batch.game[i].state[d] <= QUEUED;
    }
    if (!open && !batch.scan && known) { batch_finish("ADB"); batch.review = 1; }
}

/* the row's Install button: this game on this device, now or beside what is under way */
static void batch_want(int i, int d) {
    BatchGame *g = &batch.game[i];
    g->state[d] = QUEUED;
    g->wanted[d] = 1;
    if (g->built < 0) g->built = UNBUILT;
    batch.active = 1;
    batch.review = 0;
    batch.told_until = 0;
}

/* Each device/game pair has these checkpoints: version read, lookup, build, stream and commit.
 * A terminal result resolves all remaining work for that pair. */
static int batch_percent(int i, int d) {
    BatchGame *g = &batch.game[i];
    const Lane *l = &batch.lane[d];
    if (g->state[d] > QUEUED) return 100;
    if (g->state[d] == WAITING) return g->known ? 10 : 0;
    if (g->built != BUILT) return 20 + (g->p->job[JOB_APK].state == JOB_RUNNING ? g->p->job[JOB_APK].progress * 3 / 10 : 0);
    return l->proc && l->op == LANE_SEND && l->game == i ? 50 + l->progress / 4 : 50;
}
static int batch_total(void) {
    int sum = 0, total = batch.scan ? 0 : batch.games * batch.n;
    for (int i = 0; i < total; i++) sum += batch_percent(i % batch.games, i / batch.games);
    return total ? sum / total : 0;
}

static void batch_bar(int x, int y, int w, int pct, u32 color) {
    int h = R(5), fill = w * pct / 100;
    rrect(x, y, w, h, h/2, 0x303A4D);
    if (fill >= h) rrect(x, y, fill, h, h/2, color);
}

static const char *lane_text(const Lane *l) {
    return l->op == LANE_CHECK ? M("Checking version", "Sürüm kontrol ediliyor") :
           l->op == LANE_LIST ? M("Reading its games", "Oyunları okunuyor") :
           l->progress == 100 ? M("Installing", "Kuruluyor") : M("Sending APK", "APK aktarılıyor");
}

/* all that goes on at this moment, in one line */
static void batch_now(char *s, usize cap) {
    s[0] = 0;
    if (batch.scan) scat(s, cap, M("Scanning ADB devices", "ADB cihazları aranıyor"));
    else if (jobs_running(JOB_VERSION)) scat(s, cap, M("Reading the projects", "Projeler okunuyor"));
    for (int d = 0; d < batch.n; d++) {
        const Lane *l = &batch.lane[d];
        if (!l->proc) continue;
        if (s[0]) scat(s, cap, "   ·   ");
        scat(s, cap, batch.devices[d].model[0] ? batch.devices[d].model : batch.devices[d].serial);
        scat(s, cap, ": ");
        if (l->op != LANE_LIST) { scat(s, cap, batch.game[l->game].p->name); scat(s, cap, " "); }
        if (l->op == LANE_SEND) { scat(s, cap, str_int(l->progress)); scat(s, cap, "%"); }
        else scat(s, cap, lane_text(l));
    }
    char apks[256];
    background_text(apks, sizeof apks);
    if (apks[0]) { if (s[0]) scat(s, cap, "   ·   "); scat(s, cap, apks); }
    scat(s, cap, "   ·   ");
    seconds(s, cap, plat_now_us() - batch.started);
}

static void batch_ui(void) {
    int w = min64(gfx_w - R(20), R(820)), h = min64(gfx_h - R(20), R(560));
    int x = (gfx_w-w)/2, y = (gfx_h-h)/2, left = x+R(20), width = w-R(40);
    int top = y+R(162), bottom = y+h-R(52), step = R(62);
    int rows = max64(0, (bottom-top)/step), games = batch.games;
    int total = batch.scan ? 0 : games*batch.n;
    const char *get = M("Install","Yükle");
    int gw = bw(get,0), gx = left+width-R(18)-gw;
    if (!drawing) {
        for (int k = batch.first; k < total && k < batch.first+rows; k++)
            if (batch.game[k%games].state[k/games] == ABSENT &&
                button(gx,top+(k-batch.first)*step+R(12),gw,R(32),get,B_PRIMARY,1,0)) { batch_want(k%games,k/games); return; }
        batch.first = max64(0, min64(total-rows, batch.first-wheel));
    } else {
        int queued = 0, pct = batch_total();
        for (int k = 0; k < total; k++) queued += batch.game[k%games].state[k/games] == QUEUED;
        char s[640] = "";
        gfx_rect(0,0,gfx_w,gfx_h,0x0A0D14);
        rrect(x,y,w,h,R(16),0x171E2A);
        text(ui_bold,18,left,y+R(14),R(30),batch.review ? M("ADB results","ADB sonuçları") :
             M("ADB game updates","ADB oyun güncellemeleri"),0xFFFFFF);
        scat(s,sizeof s,str_int(pct)); scat(s,sizeof s,"%");
        text(ui_bold,18,left+width-tw(ui_bold,18,s),y+R(14),R(30),s,0x86BCFF);
        batch_bar(left,y+R(53),width,pct,batch.review ? 0x54D6AC : 0x609FFF);
        scpy(s,sizeof s,str_int(batch.n)); scat(s,sizeof s,M(" devices    /    "," cihaz    /    "));
        scat(s,sizeof s,str_int(games)); scat(s,sizeof s,M(" games    /    "," oyun    /    "));
        scat(s,sizeof s,str_int(queued)); scat(s,sizeof s,M(" pending    /    "," bekliyor    /    "));
        scat(s,sizeof s,str_int(batch.updated)); scat(s,sizeof s,M(" updated"," güncellendi"));
        text(ui_font,13,left,y+R(64),R(24),fit(ui_font,13,s,width),0xABBBD3);
        rrect(left,y+R(94),width,R(54),R(9),0x202E43);
        if (batch.review) scpy(s,sizeof s,batch.report); else batch_now(s,sizeof s);
        text(ui_bold,13,left+R(12),y+R(94),R(54),fit(ui_bold,13,s,width-R(24)),0xDAE9FF);
        for (int k = batch.first; k < total && k < batch.first+rows; k++) {
            int i = k%games, d = k/games, ry = top+(k-batch.first)*step;
            BatchGame *g = &batch.game[i];
            UsbDevice *dev = &batch.devices[d];
            Lane *l = &batch.lane[d];
            const Job *job = &g->p->job[JOB_APK];
            int state = g->state[d], here = l->proc && l->op != LANE_LIST && l->game == i;
            int building = state == QUEUED && g->built == BUILDING && job->state == JOB_RUNNING, active = here || building;
            const char *labels[] = {M("Waiting","Bekliyor"),M("Will update","Güncellenecek"),
                M("Not installed","Oyun yok"),M("Current","Güncel"),M("Updated","Güncellendi"),
                M("Skipped","Atlandı"),M("Failed","Hata")};
            const char *label = here ? lane_text(l) : building ? M("Building APK","APK derleniyor") :
                state == FAILED && g->known < 0 ? M("Version unreadable","Sürüm okunamadı") :
                state == FAILED && g->built < 0 ? M("Build failed","Derleme hatası") :
                state == QUEUED && g->built == BUILT ? M("APK ready","APK hazır, sırada") :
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
            text(ui_bold,14,b,ry+R(5),R(24),fit(ui_bold,14,g->p->name,c-b-R(8)),0xFFFFFF);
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
            int progress = batch_percent(i,d), right = left+width-R(18);
            text(ui_bold,13,c,ry+R(5),R(24),fit(ui_bold,13,label,right-c-R(48)),color);
            scpy(s,sizeof s,str_int(progress)); scat(s,sizeof s,"%");
            text(ui_font,12,right-tw(ui_font,12,s),ry+R(5),R(24),s,color);
            batch_bar(c,ry+R(36),right-c,progress,color);
        }
        if (rows && total > rows) gfx_rect(left+width-R(3),top+step*rows*batch.first/total,
            R(3),max64(R(4),step*rows*rows/total),0x6D86AC);
    }
    const char *close = batch.review ? M("Close","Kapat") : W_(T_CANCEL);
    const char *hide = M("Continue in background","Arka planda sürdür");
    int esc = !drawing && key_hit(KEY_ESC), cx = left+width-bw(close,0);
    if (batch.active && (button(left,bottom,bw(hide,0),R(32),hide,B_PRIMARY,1,0) || esc)) { batch.open = 0; return; }
    if (total > rows && drawing) {
        int hx = left+(batch.active ? bw(hide,0)+R(12) : 0);
        text(ui_font,12,hx,bottom,R(32),fit(ui_font,12,M("Scroll for more devices and games","Diğer cihaz ve oyunlar için kaydırın"),cx-hx-R(8)),0xA6B9D1);
    }
    if (button(cx,bottom,bw(close,0),R(32),close,B_PLAIN,1,0) || esc) {
        if (batch.active) { batch_stop(); batch_finish(M("Cancelled","İptal edildi")); }
        batch.review = batch.open = 0;
    }
}
