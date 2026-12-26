/* Read the project's Android arguments and inspect the selected user's launcher activities. */
enum { VERSION_LIST = USB_RETRY + 1, VERSION_INFO };
typedef struct {
    char id[256], local[128], remote[128];
    i64 local_code, remote_code;
    int present;
} VersionRow;
static struct {
    VersionRow rows[MAXP*2];
    int count, index, device, first, failed, overflow, reading;   /* reading: the projects' own versions */
} versions;

static void versions_line(char *line) {
    while (*line == ' ' || *line == '\t') line++;
    if (mobile.stage == VERSION_LIST) {
        if (starts(line,"Error") || has(line,"Exception")) versions.failed = 1;
        if (!ends(line,"/org.tough.ToughActivity") && !seq(line,"org.tough/.ToughActivity")) return;
        char *end = line;
        while (*end != '/') {
            char c = *end++;
            if (!(c == '.' || c == '_' || (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return;
        }
        if (end == line || end-line >= 256) return;
        *end = 0;
        int i = 0;
        while (i < versions.count && !seq(versions.rows[i].id,line)) i++;
        if (i == MAXP*2) { versions.overflow = 1; return; }
        if (i == versions.count) {
            versions.count++;
            versions.rows[i] = (VersionRow){.local_code=-1,.remote_code=-1};
            scpy(versions.rows[i].id,256,line);
        }
        versions.rows[i].present = 1;
        return;
    }
    VersionRow *r = &versions.rows[versions.index];
    if (mobile.stage == VERSION_INFO) {
        if (starts(line,"versionName=") && !r->remote[0] && !seq(line+12,"null"))
            scpy(r->remote,sizeof r->remote,line+12);
        if (starts(line,"versionCode=") && r->remote_code < 0) {
            line += 12;
            r->remote_code = whole_number(next_word(&line));
        }
    }
}

static void versions_select(int device) {
    versions.device = device;
    versions.count = nproj-nexamples;
    versions.first = versions.failed = versions.overflow = mobile.used = 0;
    for (int i = 0; i < versions.count; i++) {
        VersionRow *r = &versions.rows[i];
        r->present = r->remote[0] = 0;
        r->remote_code = -1;
    }
    mobile.stage = VERSION_LIST;
    const char *args[] = {mobile.adb,"-s",mobile.devices[device].serial,"shell","cmd","package",
        "query-activities","--components","--user","current","-a","android.intent.action.MAIN",
        "-c","android.intent.category.LAUNCHER",0};
    mobile.proc = proc_start(args,root);
    if (!mobile.proc) versions.failed = 1;
}

/* every project read at the same time (jobs.h); one whose APK is being built is not waited for if it is known */
static void versions_tick(void) {
    if (!versions.reading) return;
    int left = 0;
    for (int i = 0; i < nproj-nexamples; i++) {
        const Job *j = &proj[nexamples+i]->job[JOB_VERSION];
        VersionRow *r = &versions.rows[i];
        if (job_active(proj[nexamples+i],JOB_VERSION)) { left++; continue; }
        if (j->state != JOB_OK || r->local_code >= 0) continue;
        scpy(r->id,sizeof r->id,j->id);
        scpy(r->local,sizeof r->local,j->version);
        r->local_code = j->code;
    }
    if (left) return;
    versions.reading = 0;
    usb_scan();
    if (!mobile.proc) versions.failed = 1;
}

static void versions_start(void) {
    versions_open = 1;
    mobile.game = proj[0];
    mobile.count = versions.index = versions.first = versions.failed = versions.device = 0;
    mobile.success_until = 0;
    versions.count = nproj-nexamples;
    for (int i = 0; i < versions.count; i++)
        versions.rows[i] = (VersionRow){.local_code=-1,.remote_code=-1};
    for (int i = 0; i < versions.count; i++) {
        Project *p = proj[nexamples+i];
        if (p->job[JOB_VERSION].state != JOB_OK || p->job[JOB_APK].state != JOB_RUNNING) job_add(p,JOB_VERSION);
    }
    versions.reading = 1;
}

static void versions_done(int code) {
    if (mobile.used) {
        mobile.line[mobile.used] = 0;
        if (mobile.stage == USB_SCAN) usb_device(mobile.line);
        else versions_line(mobile.line);
        mobile.used = 0;
    }
    if (mobile.stage == USB_SCAN) {
        if (code) { versions.failed = 1; mobile.count = 0; }
        else if (mobile.count) versions_select(0);
        return;
    }
    if (mobile.stage == VERSION_LIST) {
        if (code || versions.failed) { versions.failed = 1; return; }
        versions.index = 0;
    } else versions.index++;
    mobile.stage = VERSION_INFO;
    for (; versions.index < versions.count; versions.index++) {
        VersionRow *r = &versions.rows[versions.index];
        if (!r->present) continue;
        const char *args[] = {mobile.adb,"-s",mobile.devices[versions.device].serial,
                              "shell","dumpsys","package",r->id,0};
        mobile.proc = proc_start(args,root);
        if (mobile.proc) return;
    }
}

static void version_cell(int x,int y,int width,const char *name,i64 code) {
    text(ui_bold,14,x,y,R(26),fit(ui_bold,14,*name ? name : "—",width),0xE5EDFA);
    if (code >= 0) {
        char value[64];
        scpy(value,sizeof value,M("Code ","Kod "));
        scat(value,sizeof value,str_int(code));
        text(ui_font,12,x,y+R(24),R(20),fit(ui_font,12,value,width),0xA4B6CE);
    }
}

static void versions_ui(void) {
    int w = min64(gfx_w-R(20),R(860)), h = min64(gfx_h-R(20),R(540));
    int x = (gfx_w-w)/2, y = (gfx_h-h)/2, left = x+R(20), width = w-R(40);
    int bottom = y+h-R(50), top = y+R(136), step = R(58);
    int rows = max64(0,(bottom-top)/step), busy = mobile.proc != 0 || versions.reading;
    int a = left+width*36/100, b = left+width*57/100, c = left+width*79/100;
    if (!drawing) versions.first = max64(0,min64(versions.count-rows,versions.first-wheel));
    if (drawing) {
        gfx_rect(0,0,gfx_w,gfx_h,0x0A0D14);
        rrect(x,y,w,h,R(16),0x171E2A);
        text(ui_bold,18,left,y+R(12),R(32),M("Android game versions","Android oyun sürümleri"),0xFFFFFF);
        char title[512] = "";
        if (mobile.count) {
            UsbDevice *d = &mobile.devices[versions.device];
            scpy(title,sizeof title,d->model); scat(title,sizeof title,"   "); scat(title,sizeof title,d->serial);
        } else if (versions.reading) {
            scpy(title,sizeof title,M("Reading the projects…","Projeler okunuyor…"));
        } else scpy(title,sizeof title,busy ? M("Scanning ADB…","ADB taranıyor…") :
                         M("No authorized device","Yetkili cihaz bağlı değil"));
        if (versions.failed) scat(title,sizeof title,M(" · ADB error"," · ADB hatası"));
        else if (versions.overflow) scat(title,sizeof title,M(" · List truncated"," · Liste sınırı aşıldı"));
        else if (busy && mobile.count) scat(title,sizeof title,M(" · Reading…"," · Okunuyor…"));
        rrect(left,y+R(52),width,R(40),R(8),0x22314A);
        text(ui_bold,13,left+R(10),y+R(52),R(40),fit(ui_bold,13,title,width-R(110)),0xADD1FF);
        text(ui_bold,13,left,y+R(98),R(32),M("Game","Oyun"),0x9FB2CC);
        text(ui_bold,13,a,y+R(98),R(32),M("Device","Cihaz"),0x9FB2CC);
        text(ui_bold,13,b,y+R(98),R(32),M("Computer","Bilgisayar"),0x9FB2CC);
        text(ui_bold,13,c,y+R(98),R(32),M("Status","Durum"),0x9FB2CC);
        for (int i=versions.first; i<versions.count && i<versions.first+rows; i++) {
            VersionRow *r = &versions.rows[i];
            int ry = top+(i-versions.first)*step, local = i<nproj-nexamples;
            const char *name = local ? proj[nexamples+i]->name : r->id;
            gfx_rect(left,ry-R(4),width,1,0x303C51);
            text(ui_bold,14,left,ry,R(26),fit(ui_bold,14,name,a-left-R(8)),0xFFFFFF);
            if (local) text(ui_font,12,left,ry+R(24),R(20),fit(ui_font,12,r->id,a-left-R(8)),0x8FA5C2);
            version_cell(a,ry,b-a-R(6),r->remote,r->remote_code);
            version_cell(b,ry,c-b-R(6),r->local,r->local_code);
            const char *status = "—";
            u32 color = 0xA3B6CC;
            if (!local) status = M("Device only","Yalnız cihazda");
            else if (r->local_code < 0) status = busy ? "…" : M("Unknown","Bilinmiyor");
            else if (!mobile.count || versions.failed) status = "—";
            else if (!r->present) status = mobile.stage == VERSION_LIST ? "…" : M("Not installed","Kurulu değil");
            else if (r->remote_code < 0) status = busy ? "…" : M("Unknown","Bilinmiyor");
            else if (r->remote_code < r->local_code) { status=M("Update available","Güncelleme var"); color=0xF6C677; }
            else if (r->remote_code > r->local_code) { status=M("Device newer","Cihaz daha yeni"); color=0x8BBFFF; }
            else { status=M("Current","Güncel"); color=0x66DCB0; }
            text(ui_bold,13,c,ry,R(44),fit(ui_bold,13,status,left+width-c-R(6)),color);
        }
        if (rows && versions.count>rows)
            gfx_rect(left+width-R(3),top+step*rows*versions.first/versions.count,R(3),
                     max64(R(4),step*rows*rows/versions.count),0x7895BC);
    }
    if (mobile.count > 1) for (int k=0;k<2;k++) {
        int next = versions.device+(k ? 1 : -1);
        if (button(left+width-R(84)+k*R(40),y+R(57),R(34),R(30),k ? ">" : "<",B_PLAIN,
                   !busy && next>=0 && next<mobile.count,0)) { versions_select(next); return; }
    }
    const char *close = busy ? W_(T_CANCEL) : M("Close","Kapat");
    if (button(left,bottom,bw(W_(T_REFRESH),0),R(32),W_(T_REFRESH),B_PLAIN,!busy,0)) versions_start();
    if (button(left+width-bw(close,0),bottom,bw(close,0),R(32),close,B_PLAIN,1,0) ||
        (!drawing && key_hit(KEY_ESC))) {
        if (mobile.proc) { proc_stop(mobile.proc); proc_free(mobile.proc); mobile.proc = 0; }
        versions_open = versions.reading = 0;
        mobile.game = 0;
    }
}
