/* Included by mobile.h. Android remembers the pairing. Only the connection
 * endpoint (never the pairing port or code) belongs in local preferences. */
enum { WIFI_PAIR = 100, WIFI_CONNECT };
static struct {
    int open, field, success;
    char ip[16], port[6], pair[6], code[7], address[24];
} wifi;

static int wifi_number(const char **p, int limit) {
    int n = 0;
    const char *start = *p;
    while (**p >= '0' && **p <= '9') {
        n = n * 10 + *(*p)++ - '0';
        if (n > limit) return -1;
    }
    return *p == start ? -1 : n;
}

static int wifi_ip(const char *s) {
    for (int i = 0; i < 4; i++) {
        if (wifi_number(&s,255) < 0) return 0;
        if (i < 3 && *s++ != '.') return 0;
    }
    return !*s;
}
static int wifi_port(const char *s) { return wifi_number(&s,65535) > 0 && !*s; }
static int wifi_serial(const char *s) { return has(s,":") || has(s,"_adb-tls-connect."); }

static void wifi_endpoint(const char *port) {
    scpy(wifi.address,sizeof wifi.address,wifi.ip);
    scat(wifi.address,sizeof wifi.address,":");
    scat(wifi.address,sizeof wifi.address,port);
}
static void wifi_pref(int save) {
    char path[1200];
    join(path,sizeof path,cfg_dir,"wireless.txt");
    if (save) {
        plat_write_file(path,wifi.address,str_len(wifi.address));
        return;
    }
    usize len = 0;
    char *p = plat_read_file(path,&len);
    if (!p) return;
    if (len < sizeof wifi.address) {
        char *port = p;
        while (*port && *port != ':') port++;
        if (*port) {
            *port++ = 0;
            if (wifi_ip(p) && wifi_port(port)) {
                scpy(wifi.ip,sizeof wifi.ip,p);
                scpy(wifi.port,sizeof wifi.port,port);
            }
        }
    }
    plat_free(p,len+1);
}
static void wifi_run(int pair) {
    if (!wifi_ip(wifi.ip) || !wifi_port(wifi.port) ||
        (pair && (!wifi_port(wifi.pair) || str_len(wifi.code)!=6))) {
        mobile.status = M("Check the IP, ports and six-digit code.","IP, portlar ve 6 haneli kodu kontrol edin.");
        return;
    }
    wifi_endpoint(pair ? wifi.pair : wifi.port);
    const char *args[] = {mobile.adb, pair ? "pair" : "connect", wifi.address, pair ? wifi.code : 0, 0};
    mobile.stage = pair ? WIFI_PAIR : WIFI_CONNECT;
    mobile.used = wifi.success = 0;
    mobile.proc = proc_start(args,mobile.game->dir);
    mem_set(wifi.code,0,sizeof wifi.code);
    mobile.status = !mobile.proc ? M("Cannot start ADB","ADB başlatılamadı") :
        pair ? M("Pairing…","Eşleniyor…") : M("Connecting…","Bağlanıyor…");
}
static void wifi_done(int code) {
    int pair = mobile.stage == WIFI_PAIR;
    if (code || !wifi.success) {
        mobile.status = pair ? M("Pairing failed. Get a fresh code and pairing port.","Eşleme başarısız. Yeni kod ve eşleme portu alın.")
                             : M("Check Wireless debugging and the connection port.","Kablosuz hata ayıklamayı ve bağlantı portunu kontrol edin.");
        return;
    }
    if (pair) { wifi_run(0); return; }
    wifi_pref(1);
    wifi.open = 0;
    usb_scan();
}

static void wifi_ui(int left,int y,int width,int bottom,int bh) {
    int busy = mobile.proc != 0;
    const char *labels[] = {M("Phone IPv4","Telefon IPv4"),M("Connection port","Bağlantı portu"),
        M("Pairing port","Eşleme portu"),M("Pairing code","Eşleme kodu")};
    char *values[] = {wifi.ip,wifi.port,wifi.pair,wifi.code};
    if (!drawing && !busy) {
        if (key_hit(KEY_TAB)) wifi.field = (wifi.field+1)%4;
        char *s = values[wifi.field];
        int n = (int)str_len(s), max = wifi.field==0 ? 15 : wifi.field==3 ? 6 : 5;
        if (n && key_hit(KEY_BACKSPACE)) s[--n] = 0;
        for (const char *c = text_typed(); c && *c && n<max; c++)
            if ((*c>='0' && *c<='9') || (wifi.field==0 && *c=='.')) { s[n++]=*c; s[n]=0; }
    }
    if (drawing) {
        text(ui_font,13,left,y+R(53),bh,M("Android 11+  /  Developer options  /  Wireless debugging",
            "Android 11+  /  Geliştirici seçenekleri  /  Kablosuz hata ayıklama"),0x9CC2FF);
        text(ui_font,13,left,y+R(161),bh,M("First connection only: Pair device with pairing code",
            "İlk bağlantı için: Eşleme koduyla cihaz eşleştir"),0x9CC2FF);
        text(ui_font,13,left,bottom-R(40),bh,fit(ui_font,13,mobile.status,width),0xD2DCEC);
    }
    int col=(width-R(10))/2;
    for (int i=0;i<4;i++) {
        int x=left+(i%2)*(col+R(10)), row=y+R(86)+(i/2)*R(108);
        if (drawing) text(ui_font,13,x,row,R(24),labels[i],0xD2DCEC);
        char shown_value[24];
        scpy(shown_value,sizeof shown_value,values[i]);
        if (i==3) for(int j=0;shown_value[j];j++) shown_value[j]='*';
        if (i==wifi.field && !busy) scat(shown_value,sizeof shown_value,"|");
        if (button(x,row+R(25),col,bh,shown_value,i==wifi.field?B_ON:B_PLAIN,!busy,0)) wifi.field=i;
    }
    const char *connect=M("Connect","Bağlan"), *pair=M("Pair and connect","Eşle ve bağlan"), *back=W_(T_CANCEL);
    if (button(left,bottom,bw(connect,0),bh,connect,B_PRIMARY,!busy,0)) wifi_run(0);
    if (button(left+bw(connect,0)+R(8),bottom,bw(pair,0),bh,pair,B_PLAIN,!busy,0)) wifi_run(1);
    if (button(left+width-bw(back,0),bottom,bw(back,0),bh,back,B_PLAIN,1,0) || (!drawing && key_hit(KEY_ESC))) {
        if (mobile.proc) {proc_stop(mobile.proc);proc_free(mobile.proc);mobile.proc=0;}
        mem_set(&wifi,0,sizeof wifi);
        usb_scan();
    }
}
