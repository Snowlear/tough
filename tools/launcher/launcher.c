/* Tough Launcher: the examples and the games made with Tough on this machine, in one window - built, run
 * and stopped with a click, the compiler's and the game's output beside them as it comes, errors in red
 * (a click opens the file at that line), warnings in yellow.
 *
 * It is a Tough program itself, drawn by the engine; what it needs from the system beyond that (other
 * programs, folders, the clipboard) is in sys_*.c. Build it once:
 *   ./build.sh tools/launcher/launcher.c --app --name "Tough Launcher"      (macOS)
 *   .\tools\launcher\build.ps1                                            (Windows: ToughLauncher.exe)
 * It finds the engine it was built from (the folder with build.sh above it), its examples, the games
 * around it (a folder whose src/main.c calls tough_run, up to two folders away from the engine's; one copy
 * of each, the nearest), and the game folders added with its button. On opening, a game is selected.
 * A game with a build script of its own (build.sh; on Windows build.ps1) is built with it, and what it made in
 * its build/<target>/ (the newest program there) is run; any other with the engine's build.sh (build.ps1)
 * into the game's own build/ folder. Either runs from the game's folder, so its files (assets/...) are found;
 * Run builds first when the program is older than the sources. Android work goes on in the background (jobs.h, the
 * ADB update in batch.h; async_test.c tries both with phones that are not there). Settings: sys_config_dir() - on macOS
 * ~/Library/Application Support/Tough Launcher, on Windows %APPDATA%\Tough Launcher - in launcher.txt. */
#include "tough.h"
#include "sys.h"
#if defined(__APPLE__)
#include "sys_macos.c"
#define SYS_TARGET(x64) ((x64) ? "macos-x64" : "macos-arm64")
#elif defined(_WIN32)
#include "sys_windows.c"
#define SYS_TARGET(x64) ((x64) ? "windows-x64" : "windows-arm64")
#endif
#if defined(__x86_64__) || defined(_M_X64)          /* the launcher's own CPU: a game run as a device is built for it */
#define NATIVE_X64 1
#else
#define NATIVE_X64 0
#endif

#define MAXP 256
#define MAXADDED 64
#define LOG_CAP (8u << 20)                           /* a log keeps its last few megabytes */

/* ---------------------------------------------------------------- words */

enum { T_EXAMPLES, T_GAMES, T_ADD, T_BUILD_RUN, T_BUILD, T_RUN, T_STOP, T_FINDER, T_TERMINAL, T_COPY,
       T_CLEAR, T_REMOVE, T_REFRESH, T_READY, T_BUILDING, T_RUNNING, T_BUILD_OK, T_BUILD_FAIL, T_EXITED,
       T_STOPPED, T_CRASHED, T_NO_MAIN, T_PICK_GAME, T_PICK_ENGINE, T_NO_ENGINE, T_KEYS, T_TARGET,
       T_RENDER, T_APP, T_NO_GPU, T_SEC, T_ERRORS, T_WARNINGS, T_TO_END, T_EMPTY, T_COPIED, T_NOT_BUILT,
       T_BUSY, T_NO_START, T_CODE, T_SIGNAL, T_NONE, T_BUILD_STOPPED, T_PLAY, T_BUILD_PLAY, T_LOG, T_HIDE_LOG,
       T_NOT_PLAYED, T_JUST_NOW, T_MIN_AGO, T_H_AGO, T_DAYS_AGO, T_MIN, T_SECS, T_FAILED_HELP, T_ABOUT, T_LAST_PLAYED,
       T_PLAY_HINT, T_ERROR, T_WARNING, T_DEVICE, T_DEVICE_SHORT, T_PICK_SUB, T_PHONES, T_TABLETS, T_HELD, T_PORTRAIT,
       T_LANDSCAPE, T_CANCEL, T_PICK_KEYS, T_PICK_OPEN, T_COUNT };

static const char *const words_en[T_COUNT] = {
    "EXAMPLES", "GAMES", "+  Add a game folder", "Build and run", "Build", "Run", "Stop",
#if defined(_WIN32)
    "Show in Explorer",
#else
    "Show in Finder",
#endif
    "Terminal", "Copy log", "Clear", "Remove from list", "Refresh", "Ready", "Building", "Running",
    "Build finished", "Build failed", "exited", "stopped", "crashed", "No src/main.c in that folder",
    "Choose the folder of a game made with Tough", "Choose the Tough folder (the one with build.sh and engine/)",
    "The Tough engine was not found", "Enter play    D device    B build    R run    L log    Esc stop", "Target",
    "Renderer", ".app bundle", "No GPU", "s", "errors", "warnings", "Jump to the end",
    "No output yet: build or run it.", "Log copied to the clipboard", "not built yet",
    "A build is already running", "Could not start", "code", "signal", "Nothing here yet: add a game folder.",
    "Build stopped", "Play", "Build and play", "Log", "Hide log", "Not played yet", "just now", "min ago", "h ago",
    "days ago", "min", "s", "The build failed. The first error is below: a click opens the file at that line.", "of about",
    "Last played", "Enter plays it", "error", "warning", "Run as a device", "Device", "the phone or tablet it opens on",
    "PHONES", "TABLETS", "Held", "Portrait", "Landscape", "Cancel",
    "Click a device    ← → ↑ ↓ choose    Enter run    Tab turn    Esc cancel",
    "The device list is already open"};

static const char *const words_tr[T_COUNT] = {
    "ÖRNEKLER", "OYUNLAR", "+  Oyun klasörü ekle", "Derle ve çalıştır", "Derle", "Çalıştır", "Durdur",
#if defined(_WIN32)
    "Dosya Gezgini'nde göster",
#else
    "Finder'da göster",
#endif
    "Terminal", "Günlüğü kopyala", "Temizle", "Listeden kaldır", "Yenile", "Hazır",
    "Derleniyor", "Çalışıyor", "Derleme tamam", "Derleme başarısız", "kapandı", "durduruldu", "çöktü",
    "Bu klasörde src/main.c yok", "Tough ile yapılmış bir oyunun klasörünü seç",
    "Tough klasörünü seç (build.sh ve engine/ olan)", "Tough motoru bulunamadı",
    "Enter oyna    D cihaz    B derle    R çalıştır    L günlük    Esc durdur", "Hedef", "Çizim", ".app paketi",
    "GPU'suz", "sn", "hata", "uyarı", "En alta in", "Henüz çıktı yok: derle ya da çalıştır.",
    "Günlük panoya kopyalandı", "henüz derlenmedi", "Zaten bir derleme sürüyor", "Başlatılamadı", "kod",
    "sinyal", "Burada henüz bir şey yok: bir oyun klasörü ekle.", "Derleme durduruldu", "Oyna", "Derle ve oyna", "Günlük", "Günlüğü gizle",
    "Henüz oynanmadı", "az önce", "dk önce", "sa önce", "gün önce", "dk", "sn",
    "Derleme başarısız. İlk hata aşağıda: tıklayınca dosya o satırda açılır.", "yaklaşık", "Son oynanış",
    "Enter ile oynanır", "hata", "uyarı", "Uygulamayı cihaza göre başlat", "Cihaza göre",
    "hangi telefonda ya da tablette açılsın?", "TELEFONLAR", "TABLETLER", "Yön", "Dikey", "Yatay", "Vazgeç",
    "Bir cihaza tıkla    ← → ↑ ↓ seç    Enter başlat    Tab döndür    Esc vazgeç",
    "Cihaz listesi zaten açık"};

static const char *const *words = words_en;
#define W_(id) (words[id])

/* ---------------------------------------------------------------- strings */

static void scpy(char *d, usize cap, const char *s) {
    usize n = str_len(s);
    if (n >= cap) n = cap - 1;
    mem_copy(d, s, n);
    d[n] = 0;
}
static void scat(char *d, usize cap, const char *s) { usize k = str_len(d); if (k < cap) scpy(d + k, cap - k, s); }
/* "1 error", "3 errors" */
static void count_text(char *d, usize cap, int n, int one, int many) {
    scat(d, cap, str_int(n));
    scat(d, cap, " ");
    scat(d, cap, words[n == 1 ? one : many]);
}
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int starts(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }
static int ends(const char *s, const char *p) { usize a = str_len(s), b = str_len(p); return a >= b && seq(s + a - b, p); }
static int has(const char *s, const char *needle) { return str_find(s, needle) >= 0; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int before(const char *a, const char *b) {    /* sorting: case ignored */
    while (*a && lower(*a) == lower(*b)) { a++; b++; }
    return lower((u8)*a) < lower((u8)*b);
}
static void join(char *d, usize cap, const char *a, const char *b) {
    scpy(d, cap, a);
    if (d[0] && !ends(d, "/")) scat(d, cap, "/");
    scat(d, cap, b);
}
static const char *base_name(const char *p) {
    const char *b = p;
    for (; *p; p++) if (*p == '/' && p[1]) b = p + 1;
    return b;
}
static void parent_of(char *d, usize cap, const char *p) {
    scpy(d, cap, p);
    usize n = str_len(d);
    while (n > 1 && d[n - 1] == '/') d[--n] = 0;
    while (n > 1 && d[n - 1] != '/') d[--n] = 0;
    if (n > 1) d[--n] = 0;
}
static int rows_of(int n, int cols) { return n <= cols ? 1 : 1 + (n - cols + cols - 3) / (cols - 2); }
static int cps(const char *s) { int n = 0; for (; *s; s++) n += ((u8)*s & 0xC0) != 0x80; return n; }   /* letters */
static const char *skip_cps(const char *s, int k) {   /* k letters on */
    while (*s && k > 0) { s++; while (((u8)*s & 0xC0) == 0x80) s++; k--; }
    return s;
}

/* ---------------------------------------------------------------- logs */

enum { K_TEXT, K_ERROR, K_WARN, K_NOTE, K_CARET, K_CMD, K_OK, K_FAIL, K_INFO };
static const u32 kind_color[] = {0xC9D1D9, 0xFF7B72, 0xE3B341, 0x79C0FF, 0x56D364, 0x8FB8FF, 0x4CC38A, 0xFF7B72, 0x8B949E};

typedef struct { u32 off, len; u8 kind; } Line;
typedef struct {
    char *text;                                      /* the lines, each with a 0 after it */
    u32 used, cap;
    Line *lines;
    int n, lcap;
    char part[2048];                                 /* the line still being written */
    int npart, esc, cr;
    int scroll;                                      /* lines up from the end; 0: following it */
} Log;

/* its Android work, a program each (jobs.h): the version read from its build script, its APK built */
enum { JOB_VERSION, JOB_APK, JOB_KINDS };
enum { JOB_NONE, JOB_QUEUED, JOB_RUNNING, JOB_OK, JOB_FAILED, JOB_STOPPED };
typedef struct {
    Proc *proc;
    int state, progress, used, batch;                /* batch: the ADB update asked for it, and may stop it */
    i64 started, code;                               /* code: Android's version code, -1 before it is known */
    char detail[128], id[256], version[128], line[2048];
} Job;

typedef struct {
    char name[128], dir[1024], src[1024], out[1024];  /* dir: where it runs; out: its build folder */
    char own[1024];                                  /* its own build script, if it has one */
    char shot[1100];                                 /* its last frame: the launcher's own folder, never the game's */
    Image *pic, *shown;                              /* that frame; made at the size shown */
    int shown_w, shown_h, shown_dim;
    i64 shown_t;
    char icon[1100];                                 /* the game's own icon, a PNG in its folder, if it has one */
    Image *icon_pic, *icon_shown;                    /* that icon; made at the list's size */
    int icon_n;
    i64 icon_t, icon_shown_t;
    i64 pic_t, played, play_secs, build_secs;        /* the frame's time; when last played, for how long; a build's length */
    int fresh, show_log;                             /* its program is there and newer than its sources; the log shown */
    int example, added, last, built, errors, warnings;
    Job job[JOB_KINDS];
    Log log;
} Project;

static Project *counting;                            /* whose errors and warnings the build's lines are */

static int classify(const char *s) {
    if (has(s, "error:") || has(s, "errors generated") || has(s, "error generated") || starts(s, "Undefined symbols"))
        return K_ERROR;
    if (has(s, "warning:") || has(s, "warnings generated") || has(s, "warning generated")) return K_WARN;
    if (starts(s, "ld: ") || has(s, "linker command failed")) return K_ERROR;
    if (has(s, "note:") || starts(s, "tough: ")) return K_NOTE;
    int mark = 0;
    for (const char *p = s; *p; p++) {
        if (*p == '^' || *p == '~') mark = 1;
        else if (*p != ' ' && *p != '|') { mark = 0; break; }
    }
    if (mark) return K_CARET;
    if (starts(s, "macos-arm64 ") || starts(s, "macos-x64 ") || starts(s, "macos-universal ")) return K_OK;
    return K_TEXT;
}

static void log_free(Log *g) {
    if (g->text) plat_free(g->text, g->cap);
    if (g->lines) plat_free(g->lines, sizeof(Line) * (usize)g->lcap);
    mem_set(g, 0, sizeof *g);
}

static void log_line(Log *g, const char *s, int kind) {
    u32 n = (u32)str_len(s);
    if (g->used + n + 1 > g->cap) {
        if (g->cap >= LOG_CAP && g->n > 1) {         /* full: the older half goes */
            int k = g->n / 2;
            u32 from = g->lines[k].off;
            char *t = plat_alloc(g->cap);
            mem_copy(t, g->text + from, g->used - from);
            plat_free(g->text, g->cap);
            g->text = t;
            g->used -= from;
            for (int i = k; i < g->n; i++) { g->lines[i - k] = g->lines[i]; g->lines[i - k].off -= from; }
            g->n -= k;
            if (g->scroll > g->n - 1) g->scroll = g->n - 1;
        }
        if (g->used + n + 1 > g->cap) {
            u32 cap = g->cap ? g->cap : 1u << 16;
            while (cap < g->used + n + 1) cap *= 2;
            char *t = plat_alloc(cap);
            if (g->text) { mem_copy(t, g->text, g->used); plat_free(g->text, g->cap); }
            g->text = t;
            g->cap = cap;
        }
    }
    if (g->n == g->lcap) {
        int lcap = g->lcap ? g->lcap * 2 : 1024;
        Line *l = plat_alloc(sizeof(Line) * (usize)lcap);
        if (g->lines) { mem_copy(l, g->lines, sizeof(Line) * (usize)g->n); plat_free(g->lines, sizeof(Line) * (usize)g->lcap); }
        g->lines = l;
        g->lcap = lcap;
    }
    mem_copy(g->text + g->used, s, n + 1);
    g->lines[g->n++] = (Line){g->used, n, (u8)kind};
    g->used += n + 1;
    if (g->scroll > 0) g->scroll++;                  /* scrolled back: what is on screen stays */
    if (counting && kind == K_ERROR && has(s, "error:")) counting->errors++;
    if (counting && kind == K_WARN && has(s, "warning:")) counting->warnings++;
}

static void log_end_part(Log *g) {
    if (!g->npart) return;
    g->part[g->npart] = 0;
    log_line(g, g->part, classify(g->part));
    g->npart = 0;
}

/* a program's output: lines, without the terminal's colour codes */
static void log_write(Log *g, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        u8 c = (u8)b[i];
        if (g->esc) {
            if (g->esc == 1) g->esc = c == '[' ? 2 : 0;
            else if (c >= 0x40 && c <= 0x7E) g->esc = 0;
            continue;
        }
        if (g->cr && c != '\n') g->npart = 0;        /* a line written over itself (a progress count) */
        g->cr = 0;
        if (c == 0x1B) { g->esc = 1; continue; }
        if (c == '\r') { g->cr = 1; continue; }
        if (c == '\n') {
            g->part[g->npart] = 0;
            log_line(g, g->part, classify(g->part));
            g->npart = 0;
            continue;
        }
        if (c == '\t') {
            do g->part[g->npart++] = ' '; while (g->npart & 3);
        } else if (c >= 32) g->part[g->npart++] = (char)c;
        if (g->npart >= (int)sizeof g->part - 8) log_end_part(g);
    }
}

static int clock_text(char *d) {                     /* [14:05:09] */
    int t = sys_time_of_day();
    int v[3] = {t / 3600, t / 60 % 60, t % 60};
    int n = 0;
    d[n++] = '[';
    for (int i = 0; i < 3; i++) {
        if (i) d[n++] = ':';
        d[n++] = (char)('0' + v[i] / 10);
        d[n++] = (char)('0' + v[i] % 10);
    }
    d[n++] = ']';
    d[n++] = ' ';
    d[n] = 0;
    return n;
}

static void log_say(Log *g, int kind, const char *a, const char *b, const char *c) {
    char s[2048];
    clock_text(s);
    scat(s, sizeof s, a);
    if (b) scat(s, sizeof s, b);
    if (c) scat(s, sizeof s, c);
    log_end_part(g);
    log_line(g, s, kind);
}

/* "/path/file.c:12:5: error: ..." (or "C:\path\file.c:...") -> the file, the line, the column */
static int location(const char *s, char *file, usize cap, int *line, int *col) {
    if (s[0] != '/' && !(s[0] && s[1] == ':' && (s[2] == '\\' || s[2] == '/'))) return 0;
    for (int i = 1; s[i]; i++) {
        if (s[i] != ':' || s[i + 1] < '0' || s[i + 1] > '9') continue;
        int j = i + 1, l = 0, c = 0;
        while (s[j] >= '0' && s[j] <= '9') l = l * 10 + (s[j++] - '0');
        if (s[j] != ':') continue;
        if (s[j + 1] >= '0' && s[j + 1] <= '9')
            for (j++; s[j] >= '0' && s[j] <= '9'; j++) c = c * 10 + (s[j] - '0');
        if ((usize)i >= cap) return 0;
        mem_copy(file, s, (usize)i);
        file[i] = 0;
        *line = l;
        *col = c;
        return sys_exists(file);
    }
    return 0;
}

#include "png.h"

/* ---------------------------------------------------------------- projects */

static Project *proj[MAXP];
static int nproj, nexamples, sel;
static char root[1024], cfg_dir[1024], cfg_path[1024];
static char added[MAXADDED][1024];
static int nadded, target_x64, renderer, make_app;
static char want_sel[1024];
static char last_dev[64];                            /* the device last run as, and how it was held (1: sideways) */
static int last_held;

static Proc *build_p, *run_p, *pick_p;               /* pick_p: the device list, in a window of its own */
static Project *build_of, *run_of, *pick_of;
static int run_after, run_stopping, build_stopping;
static i64 build_t0, run_t0;

static char msg[256];
static i64 msg_until;
static void say(const char *s) { scpy(msg, sizeof msg, s); msg_until = plat_now_us() + 3000000; }

static int is_root(const char *d) {
    char a[1100], b[1100];
    join(a, sizeof a, d, "build.sh");
    join(b, sizeof b, d, "engine/tough.h");
    return sys_exists(a) && sys_exists(b);
}

static int main_file(const char *dir, char *src, usize cap) {
    join(src, cap, dir, "src/main.c");
    if (sys_exists(src)) return 1;
    join(src, cap, dir, "main.c");
    return sys_exists(src);
}

/* when each was played and built: "stat <played> <seconds played> <seconds to build> <main file>" */
static struct { char src[1024]; i64 played, play_secs, build_secs; } stats[MAXP];
static int nstats;

static void save_config(void) {
    if (!cfg_path[0]) return;
    static char t[MAXADDED * 1100 + 8192];
    t[0] = 0;
    usize cap = sizeof t;
    if (root[0]) { scat(t, cap, "engine "); scat(t, cap, root); scat(t, cap, "\n"); }
    scat(t, cap, target_x64 ? "target x64\n" : "target arm64\n");
    scat(t, cap, "renderer "); scat(t, cap, str_int(renderer)); scat(t, cap, "\n");
    scat(t, cap, make_app ? "app 1\n" : "app 0\n");
    if (sel >= 0 && sel < nproj) { scat(t, cap, "selected "); scat(t, cap, proj[sel]->src); scat(t, cap, "\n"); }
    if (last_dev[0]) { scat(t, cap, "device "); scat(t, cap, last_dev); scat(t, cap, last_held ? " l\n" : " p\n"); }
    for (int i = 0; i < nadded; i++) { scat(t, cap, "game "); scat(t, cap, added[i]); scat(t, cap, "\n"); }
    for (int i = 0; i < nproj; i++) {
        const Project *p = proj[i];
        if (!p->played && !p->build_secs) continue;
        scat(t, cap, "stat "); scat(t, cap, str_int(p->played)); scat(t, cap, " "); scat(t, cap, str_int(p->play_secs));
        scat(t, cap, " "); scat(t, cap, str_int(p->build_secs)); scat(t, cap, " "); scat(t, cap, p->src); scat(t, cap, "\n");
    }
    sys_mkdirs(cfg_dir);
    plat_write_file(cfg_path, t, str_len(t));
}

static void load_config(char *engine, usize cap) {
    usize size = 0;
    char *t = plat_read_file(cfg_path, &size);
    if (!t) return;
    for (char *l = t; *l;) {
        char *e = l;
        while (*e && *e != '\n') e++;
        char c = *e;
        *e = 0;
        if (starts(l, "engine ")) scpy(engine, cap, l + 7);
        else if (starts(l, "target ")) target_x64 = seq(l + 7, "x64");
        else if (starts(l, "renderer ")) renderer = (int)clamp64(str_to_int(l + 9), 0, 2);
        else if (starts(l, "app ")) make_app = l[4] == '1';
        else if (starts(l, "selected ")) scpy(want_sel, sizeof want_sel, l + 9);
        else if (starts(l, "device ")) {             /* "device iphone-17-pro l" */
            int k = 0;
            while (l[7 + k] && l[7 + k] != ' ' && k < (int)sizeof last_dev - 1) { last_dev[k] = l[7 + k]; k++; }
            last_dev[k] = 0;
            last_held = l[7 + k] == ' ' && l[8 + k] == 'l';
        }
        else if (starts(l, "game ") && nadded < MAXADDED) scpy(added[nadded++], sizeof added[0], l + 5);
        else if (starts(l, "stat ") && nstats < MAXP) {
            const char *q = l + 5;
            i64 v[3];
            for (int k = 0; k < 3; k++) { v[k] = str_to_int(q); while (*q && *q != ' ') q++; while (*q == ' ') q++; }
            stats[nstats].played = v[0]; stats[nstats].play_secs = v[1]; stats[nstats].build_secs = v[2];
            scpy(stats[nstats++].src, sizeof stats[0].src, q);
        }
        *e = c;
        l = c ? e + 1 : e;
    }
    plat_free(t, size + 1);
}

static int project_held(const Project *p);

/* the scan keeps the projects it already had (their logs, a build going on) */
static Project *old[MAXP];
static int nold;
static Project *list[MAXP];
static int nlist;

static Project *take(const char *src) {
    for (int i = 0; i < nold; i++)
        if (old[i] && seq(old[i]->src, src)) { Project *p = old[i]; old[i] = 0; return p; }
    return plat_alloc(sizeof(Project));
}

static Project *add_project(const char *name, const char *dir, const char *src, const char *out, int example, int user) {
    if (nlist >= MAXP) return 0;
    for (int i = 0; i < nlist; i++) if (seq(list[i]->src, src)) { list[i]->added |= user; return list[i]; }
    Project *p = take(src);
    scpy(p->name, sizeof p->name, name);
    scpy(p->dir, sizeof p->dir, dir);
    scpy(p->src, sizeof p->src, src);
    scpy(p->out, sizeof p->out, out);
    p->example = example;
    p->added = user;
    p->own[0] = 0;
    if (!p->shot[0]) {                               /* new to the list: its frame's file, its times */
        u32 h = 2166136261u;
        for (const char *c = src; *c; c++) h = (h ^ (u8)*c) * 16777619u;
        join(p->shot, sizeof p->shot, cfg_dir, "shots/");
        scat(p->shot, sizeof p->shot, name);
        scat(p->shot, sizeof p->shot, "-");
        scat(p->shot, sizeof p->shot, str_int(h % 1000000));
        scat(p->shot, sizeof p->shot, ".bmp");
        for (int i = 0; i < nstats; i++)
            if (seq(stats[i].src, src)) { p->played = stats[i].played; p->play_secs = stats[i].play_secs; p->build_secs = stats[i].build_secs; }
    }
    list[nlist++] = p;
    return p;
}

static void on_example(void *ctx, const char *name, int is_dir) {
    if (is_dir || !ends(name, ".c")) return;
    char src[1100], out[1100], n[128];
    join(src, sizeof src, root, "examples");
    join(src, sizeof src, src, name);
    join(out, sizeof out, root, "build");
    scpy(n, sizeof n, name);
    n[str_len(n) - 2] = 0;
    add_project(n, root, src, out, 1, 0);
}

/* a game's icon: the largest square icon*.png in store/, store/google-play/, store/app-store/, assets/icon/,
 * assets/, icon/, screens/ or its own folder (the first of them that has one), else Android's ic_launcher.png */
static char icon_in[1100], icon_best[1100];
static u32 icon_size;
static void on_icon(void *ctx, const char *name, int is_dir) {
    (void)ctx;
    if (is_dir || !starts(name, "icon") || !ends(name, ".png")) return;
    char path[1100];
    join(path, sizeof path, icon_in, name);
    usize size = 0;
    u8 *b = plat_read_file(path, &size);
    if (!b) return;
    u32 w = size > 24 ? be32(b + 16) : 0, h = size > 24 ? be32(b + 20) : 0;
    if (w == h && w <= 2048 && w > icon_size) { icon_size = w; scpy(icon_best, sizeof icon_best, path); }
    plat_free(b, size + 1);
}

static void icon_find(Project *p) {
    static const char *const in[] = {"store", "store/google-play", "store/app-store", "assets/icon", "assets", "icon", "screens", ""};
    static const char *const android[] = {"xxxhdpi", "xxhdpi", "xhdpi", "hdpi", "mdpi"};
    icon_size = 0;
    icon_best[0] = 0;
    for (int i = 0; i < 8 && !icon_size; i++) {
        if (in[i][0]) join(icon_in, sizeof icon_in, p->dir, in[i]);
        else scpy(icon_in, sizeof icon_in, p->dir);
        if (sys_exists(icon_in)) sys_list(icon_in, on_icon, 0);
    }
    for (int i = 0; i < 5 && !icon_best[0]; i++) {
        char path[1100];
        join(path, sizeof path, p->dir, "android/res/mipmap-");
        scat(path, sizeof path, android[i]);
        scat(path, sizeof path, "/ic_launcher.png");
        if (sys_exists(path)) scpy(icon_best, sizeof icon_best, path);
    }
    if (seq(p->icon, icon_best)) return;
    scpy(p->icon, sizeof p->icon, icon_best);
    p->icon_t = 0;                                   /* another file: read at the next look */
    image_free(p->icon_pic);
    p->icon_pic = 0;
}

static void add_game(const char *dir, int user) {
    char src[1100], out[1100], own[1100];
    if (!main_file(dir, src, sizeof src)) return;
    if (!user)                                       /* a copy of a game found nearer the engine: that one only */
        for (int i = 0; i < nlist; i++)
            if (!list[i]->example && seq(list[i]->name, base_name(dir)) && !seq(list[i]->dir, dir)) return;
    join(out, sizeof out, dir, "build");
#if defined(_WIN32)
    join(own, sizeof own, dir, "build.ps1");
#else
    join(own, sizeof own, dir, "build.sh");
#endif
    Project *p = add_project(base_name(dir), dir, src, out, 0, user);
    if (p && sys_exists(own)) scpy(p->own, sizeof p->own, own);
    if (p) icon_find(p);
}

/* found on its own: a folder whose main file runs Tough */
static int is_game(const char *dir) {
    char src[1100];
    if (seq(dir, root) || !main_file(dir, src, sizeof src)) return 0;
    usize size = 0;
    char *t = plat_read_file(src, &size);
    if (!t) return 0;
    int yes = has(t, "tough_run");
    plat_free(t, size + 1);
    return yes;
}

static int scan_depth;
static void on_folder(void *ctx, const char *name, int is_dir) {
    if (!is_dir || seq(name, "build") || seq(name, "node_modules") || seq(name, "Library")) return;
    char dir[1100];
    join(dir, sizeof dir, (const char *)ctx, name);
    if (is_game(dir)) { add_game(dir, 0); return; }
    if (scan_depth < 1) { scan_depth++; sys_list(dir, on_folder, dir); scan_depth--; }   /* one level further in */
}

static void sort(Project **a, int n) {
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && before(a[j]->name, a[j - 1]->name); j--) { Project *t = a[j]; a[j] = a[j - 1]; a[j - 1] = t; }
}

static void scan(void) {
    char keep[1024] = "";
    if (sel >= 0 && sel < nproj) scpy(keep, sizeof keep, proj[sel]->src);
    else scpy(keep, sizeof keep, want_sel);
    nold = nproj;
    for (int i = 0; i < nproj; i++) old[i] = proj[i];
    nlist = 0;
    if (root[0]) {
        char d[1100];
        join(d, sizeof d, root, "examples");
        sys_list(d, on_example, 0);
        sort(list, nlist);
        nexamples = nlist;
        for (int i = 0; i < nadded; i++) add_game(added[i], 1);
        parent_of(d, sizeof d, root);                /* the engine's neighbours and theirs: */
        scan_depth = 0;                              /* ~/Documents/GitHub/tough finds */
        if (!starts(sys_home(), d)) sys_list(d, on_folder, d);   /* ~/Documents/GitHub/game and */
        parent_of(d, sizeof d, d);                   /* ~/Documents/game/game */
        if (!starts(sys_home(), d)) { scan_depth = 0; sys_list(d, on_folder, d); }   /* never ~ or above it */
        sort(list + nexamples, nlist - nexamples);
    }
    for (int i = 0; i < nold; i++)                   /* gone from the list: freed, unless still busy */
        if (old[i] && !project_held(old[i])) {
            if (old[i] == pick_of) pick_of = 0;      /* its device list's answer goes nowhere */
            log_free(&old[i]->log);
            image_free(old[i]->pic); image_free(old[i]->shown);
            image_free(old[i]->icon_pic); image_free(old[i]->icon_shown);
            plat_free(old[i], sizeof(Project));
        }
    nproj = nlist;
    for (int i = 0; i < nproj; i++) proj[i] = list[i];
    sel = nproj ? 0 : -1;
    for (int i = 0; i < nproj; i++) if (seq(proj[i]->src, keep)) sel = i;
}

/* the program a game's own script made in its build folder: on Windows an .exe, on the Mac a file without a
 * dot or a .app; one the script names ("the-crime") before any other there, then the newest */
static char newest_in[1100], newest_exe[1200];
static const char *newest_script;
static i64 newest_t;
static void on_built(void *ctx, const char *name, int is_dir) {
    (void)ctx;
    char path[1200];
#if defined(_WIN32)
    if (is_dir || !ends(name, ".exe")) return;
    join(path, sizeof path, newest_in, name);
#else
    if (is_dir && ends(name, ".app")) {
        join(path, sizeof path, newest_in, name);
        scat(path, sizeof path, "/Contents/MacOS/");
        usize n = str_len(path), k = str_len(name) - 4;
        if (n + k < sizeof path) { mem_copy(path + n, name, k); path[n + k] = 0; }
    } else if (!is_dir && str_find(name, ".") < 0) join(path, sizeof path, newest_in, name);
    else return;
#endif
    char quoted[200] = "\"";
    scat(quoted, sizeof quoted, name);
    usize q = str_len(quoted);
    if (q > 5 && ends(quoted, ".exe")) quoted[q - 4] = 0;
    else if (q > 5 && ends(quoted, ".app")) quoted[q - 4] = 0;
    scat(quoted, sizeof quoted, "\"");
    i64 t = sys_mtime(path) + (newest_script && has(newest_script, quoted) ? ((i64)1 << 40) : 0);
    if (t > newest_t) { newest_t = t; scpy(newest_exe, sizeof newest_exe, path); }
}

static void exe_for(const Project *p, int x64, char *d, usize cap) {
    if (p->own[0]) {                                 /* made by its own script: whatever it made there */
        join(newest_in, sizeof newest_in, p->out, SYS_TARGET(x64));
        newest_t = 0;
        newest_exe[0] = 0;
        usize size = 0;
        char *body = plat_read_file(p->own, &size);
        newest_script = body;
        sys_list(newest_in, on_built, 0);
        newest_script = 0;
        if (body) plat_free(body, size + 1);
        if (newest_exe[0]) { scpy(d, cap, newest_exe); return; }
    }
    join(d, cap, p->out, SYS_TARGET(x64));
    join(d, cap, d, p->name);
#if defined(_WIN32)
    scat(d, cap, ".exe");
#endif
    if (make_app) {
        scat(d, cap, ".app/Contents/MacOS/");
        scat(d, cap, p->name);
    }
}
static void exe_of(const Project *p, char *d, usize cap) { exe_for(p, target_x64, d, cap); }

static const char *shown(const char *path) {        /* a path, shorter: from the engine's folder or ~ */
    static char s[1100];
    usize r = str_len(root), h = str_len(sys_home());
    if (root[0] && starts(path, root) && path[r] == '/') return path + r + 1;
    if (h > 1 && starts(path, sys_home()) && path[h] == '/') { s[0] = '~'; scpy(s + 1, sizeof s - 1, path + h); return s; }
    return path;
}

static void start_run_as(Project *p, const char *dev);
static void start_build_for(Project *p, int then_run, int x64, const char *dev);
static void seconds(char *d, usize cap, i64 us);
static void pump(Proc **pp, Project *p, int is_build);

/* the newest of the main file's folder's .c and .h files and the build script */
static i64 src_t;
static char src_in[1100];
static void on_source(void *ctx, const char *name, int is_dir) {
    (void)ctx;
    if (is_dir || !(ends(name, ".c") || ends(name, ".h"))) return;
    char path[1200];
    join(path, sizeof path, src_in, name);
    i64 t = sys_mtime(path);
    if (t > src_t) src_t = t;
}
static int stale(const Project *p, const char *exe) {
    parent_of(src_in, sizeof src_in, p->src);
    src_t = p->own[0] ? sys_mtime(p->own) : 0;
    sys_list(src_in, on_source, 0);
    return sys_mtime(exe) < src_t;
}

#include "jobs.h"

static void stop_running(void) {                     /* the program that runs: ended, and its end told */
    if (!run_p) return;
    run_stopping = 1;
    proc_stop(run_p);
    pump(&run_p, run_of, 0);
}

/* built for the chosen CPU (x64: 1) - the target chip's, or the launcher's own for a game run as a device - and,
 * when then_run, run after as `after_dev` says (a device, or "" for this computer) */
static char after_dev[96];
static void start_build_for(Project *p, int then_run, int x64, const char *dev) {
    if (build_p) { say(W_(T_BUSY)); return; }
    if (job_running(p)) {                            /* its Android build uses the same folder: right after it */
        later.p = p;
        later.run = then_run;
        later.x64 = x64;
        scpy(later.dev, sizeof later.dev, dev);
        say(M("Starts as soon as this game's Android build ends", "Bu oyunun Android derlemesi bitince başlayacak"));
        return;
    }
    if (run_p && run_of == p) stop_running();      /* its program is about to be replaced */
    char script[1100];
    if (p->own[0]) {                                 /* its own script, with what it says it takes */
        usize size = 0;
        char *body = plat_read_file(p->own, &size);
        int takes_target = body && (has(body, "$Target") || has(body, "--target")), takes_engine = body && has(body, "$Engine");
        if (body) plat_free(body, size + 1);
#if defined(_WIN32)
        const char *argv[16] = {"powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", p->own};
        int n = 6;
        char cmd[1200] = "> .\\build.ps1";
        if (takes_target) { argv[n++] = "-Target"; argv[n++] = SYS_TARGET(x64); scat(cmd, sizeof cmd, " -Target "); scat(cmd, sizeof cmd, SYS_TARGET(x64)); }
        if (takes_engine) { argv[n++] = "-Engine"; argv[n++] = root; scat(cmd, sizeof cmd, " -Engine "); scat(cmd, sizeof cmd, shown(root)); }
#else
        const char *argv[16] = {"/bin/bash", p->own};
        int n = 2;
        char cmd[1200] = "$ ./build.sh";
        if (takes_target) { argv[n++] = "--target"; argv[n++] = SYS_TARGET(x64); scat(cmd, sizeof cmd, " --target "); scat(cmd, sizeof cmd, SYS_TARGET(x64)); }
        (void)takes_engine;
#endif
        argv[n] = 0;
        p->errors = p->warnings = 0;
        log_say(&p->log, K_CMD, cmd, 0, 0);
        p->log.scroll = 0;
        build_p = proc_start(argv, p->dir);
        if (!build_p) { log_say(&p->log, K_FAIL, "-- ", W_(T_NO_START), 0); p->last = 2; return; }
        build_of = p;
        build_t0 = plat_now_us();
        run_after = then_run;
        scpy(after_dev, sizeof after_dev, dev);
        build_stopping = 0;
        return;
    }
#if defined(_WIN32)
    join(script, sizeof script, root, "build.ps1");
    const char *argv[] = {"powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, p->src,
                          "-Target", SYS_TARGET(x64), "-OutDir", p->out, "-Name", p->name, 0};
    char cmd[1200] = "> .\\build.ps1 ";
    scat(cmd, sizeof cmd, shown(p->src));
    if (!x64) scat(cmd, sizeof cmd, " -Target windows-arm64");
    if (!p->example) { scat(cmd, sizeof cmd, " -OutDir "); scat(cmd, sizeof cmd, shown(p->out)); }
#else
    join(script, sizeof script, root, "build.sh");
    const char *argv[] = {"/bin/bash", script, p->src, "--target", SYS_TARGET(x64),
                          "--out", p->out, "--name", p->name, make_app ? "--app" : 0, 0};
    char cmd[1200] = "$ ./build.sh ";
    scat(cmd, sizeof cmd, shown(p->src));
    if (x64) scat(cmd, sizeof cmd, " --target macos-x64");
    if (!p->example) { scat(cmd, sizeof cmd, " --out "); scat(cmd, sizeof cmd, shown(p->out)); }
    if (make_app) scat(cmd, sizeof cmd, " --app");
#endif
    p->errors = p->warnings = 0;
    log_say(&p->log, K_CMD, cmd, 0, 0);
    p->log.scroll = 0;
    build_p = proc_start(argv, p->dir);
    if (!build_p) { log_say(&p->log, K_FAIL, "-- ", W_(T_NO_START), 0); p->last = 2; return; }
    build_of = p;
    build_t0 = plat_now_us();
    run_after = then_run;
    scpy(after_dev, sizeof after_dev, dev);
    build_stopping = 0;
}
static void start_build(Project *p, int then_run) { start_build_for(p, then_run, target_x64, ""); }

/* run it: on this computer (dev ""), or as a phone or tablet (dev "iphone-17-pro,landscape": the engine's
 * --device=), then built for the launcher's own CPU */
static char run_dev[64];                             /* the device's name while it runs as one */
static void start_run_as(Project *p, const char *dev) {
    char exe[1200];
    int x64 = dev[0] ? NATIVE_X64 : target_x64;
    exe_for(p, x64, exe, sizeof exe);
    if (!sys_exists(exe) || stale(p, exe)) { start_build_for(p, 1, x64, dev); return; }   /* older than its sources: built first */
    stop_running();                                  /* one game at a time */
    const char *flag = renderer == 1 ? "--cpu" : renderer == 2 ? "--gdi" : 0;
    char frame[1200] = "--lastframe=", shots[1100];     /* the engine leaves its last frame there (last on the line) */
    scat(frame, sizeof frame, p->shot);
    parent_of(shots, sizeof shots, p->shot);
    sys_mkdirs(shots);
    char device[128] = "--device=";
    scat(device, sizeof device, dev);
    const char *argv[5];
    int n = 0;
    argv[n++] = exe;
    if (dev[0]) argv[n++] = device;
    if (flag) argv[n++] = flag;
    argv[n++] = frame;
    argv[n] = 0;
    char cmd[1300] = "$ ";
    scat(cmd, sizeof cmd, shown(exe));
    if (dev[0]) { scat(cmd, sizeof cmd, " "); scat(cmd, sizeof cmd, device); }
    if (flag) { scat(cmd, sizeof cmd, " "); scat(cmd, sizeof cmd, flag); }
    log_say(&p->log, K_CMD, cmd, 0, 0);
    p->log.scroll = 0;
    run_p = proc_start(argv, p->dir);
    if (!run_p) { log_say(&p->log, K_FAIL, "-- ", W_(T_NO_START), 0); return; }
    run_of = p;
    run_t0 = plat_now_us();
    run_stopping = 0;
    const Device *d = dev[0] ? device_find(dev) : 0;
    scpy(run_dev, sizeof run_dev, d ? d->name : "");
}
static void start_run(Project *p) { start_run_as(p, ""); }

static void stop(Project *p) {
    if (run_p && (!p || run_of == p)) { run_stopping = 1; proc_stop(run_p); return; }
    if (build_p && (!p || build_of == p)) { build_stopping = 1; run_after = 0; proc_stop(build_p); return; }
    if (later.p && (!p || later.p == p)) { later.p = 0; return; }
    if (!p && sel >= 0 && sel < nproj && !proj[sel]->job[JOB_APK].batch) p = proj[sel];   /* Esc: not what the ADB update builds */
    if (p) job_stop(p, JOB_APK);
}

static void seconds(char *d, usize cap, i64 us) {
    scat(d, cap, str_fixed(us / 1000, 1, 1000));
    scat(d, cap, " ");
    scat(d, cap, W_(T_SEC));
}

/* what a program wrote since the last step, and its end */
static void pump(Proc **pp, Project *p, int is_build) {
    static char buf[1 << 16];
    int n, total = 0;
    counting = is_build ? p : 0;
    while (total < (1 << 20) && (n = proc_read(*pp, buf, sizeof buf)) > 0) { log_write(&p->log, buf, n); total += n; }
    int code;
    if (!proc_done(*pp, &code)) { counting = 0; return; }
    for (int k = 0; k < 64 && (n = proc_read(*pp, buf, sizeof buf)) > 0; k++) log_write(&p->log, buf, n);
    log_end_part(&p->log);
    counting = 0;
    char s[512] = "-- ";
    i64 took = plat_now_us() - (is_build ? build_t0 : run_t0);
    int kind;
    if (is_build) {
        int stopped = build_stopping && code != 0;
        kind = code == 0 ? K_OK : stopped ? K_INFO : K_FAIL;
        scat(s, sizeof s, code == 0 ? W_(T_BUILD_OK) : stopped ? W_(T_BUILD_STOPPED) : W_(T_BUILD_FAIL));
        if (code != 0 && !stopped) { scat(s, sizeof s, " ("); scat(s, sizeof s, W_(T_CODE)); scat(s, sizeof s, " "); scat(s, sizeof s, str_int(code)); scat(s, sizeof s, ")"); }
        scat(s, sizeof s, " · ");
        seconds(s, sizeof s, took);
        if (p->errors) { scat(s, sizeof s, " · "); count_text(s, sizeof s, p->errors, T_ERROR, T_ERRORS); }
        if (p->warnings) { scat(s, sizeof s, " · "); count_text(s, sizeof s, p->warnings, T_WARNING, T_WARNINGS); }
        p->last = code == 0 ? 1 : stopped ? p->last : 2;
        if (code == 0) { p->build_secs = took / 1000000; p->fresh = 1; save_config(); }
    } else {
        scat(s, sizeof s, p->name);
        scat(s, sizeof s, " ");
        if (code < 0 && run_stopping) { kind = K_INFO; scat(s, sizeof s, W_(T_STOPPED)); }
        else if (code < 0) {
            kind = K_FAIL;
            scat(s, sizeof s, W_(T_CRASHED));
            scat(s, sizeof s, " ("); scat(s, sizeof s, W_(T_SIGNAL)); scat(s, sizeof s, " ");
            scat(s, sizeof s, str_int(-code)); scat(s, sizeof s, ")");
        } else {
            kind = code == 0 ? K_INFO : K_FAIL;
            scat(s, sizeof s, W_(T_EXITED));
            scat(s, sizeof s, " ("); scat(s, sizeof s, W_(T_CODE)); scat(s, sizeof s, " ");
            scat(s, sizeof s, str_int(code)); scat(s, sizeof s, ")");
        }
        scat(s, sizeof s, " · ");
        seconds(s, sizeof s, took);
        p->played = sys_now();
        p->play_secs = took / 1000000;
        save_config();
    }
    log_say(&p->log, kind, s, 0, 0);
    proc_free(*pp);
    *pp = 0;
    if (is_build) {
        char dev[96];
        int then = code == 0 && run_after;
        scpy(dev, sizeof dev, after_dev);
        build_of = 0;
        run_after = 0;
        after_dev[0] = 0;
        if (then) start_run_as(p, dev);
    } else { run_of = 0; run_dev[0] = 0; }
}

/* ---------------------------------------------------------------- drawing helpers */

static Font *ui_font, *ui_bold, *mono;
static f32 u = 1;                                    /* pixels per point */
static int drawing, clicked, mx, my, wheel;

static int R(f32 v) { return (int)(v * u + 0.5f); }

static void rrect(int x, int y, int w, int h, int r, u32 c) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    if (r < 2) { gfx_rect(x, y, w, h, c); return; }
    gfx_rect(x + r, y, w - 2 * r, h, c);
    gfx_rect(x, y + r, r, h - 2 * r, c);
    gfx_rect(x + w - r, y + r, r, h - 2 * r, c);
    gfx_circle(x + r, y + r, r, c);
    gfx_circle(x + w - r - 1, y + r, r, c);
    gfx_circle(x + r, y + h - r - 1, r, c);
    gfx_circle(x + w - r - 1, y + h - r - 1, r, c);
}

static int tw(Font *f, f32 pt, const char *s) {
    if (!f) return gfx_text_width(s, (int)max64(R(1.5f), 1));
    return text_width(f, pt * u, s, 0);
}

/* text in a box of height h at y, upright in its middle */
static int text(Font *f, f32 pt, int x, int y, int h, const char *s, u32 color) {
    if (!f) {
        int sc = (int)max64(R(1.5f), 1);
        gfx_text(x, y + (h - 5 * sc) / 2, s, sc, color);
        return x + gfx_text_width(s, sc);
    }
    f32 px = pt * u;
    int cap = (int)(font_cap(f, px) + 0.5f);
    return text_draw(f, px, x, y + (h - cap) / 2, s, color, 0, 0, 0);
}

/* ---------------------------------------------------------------- the logo: the app's icon, from logo.h */

#include "logo.h"

static u8 logo_src[LOGO_N * LOGO_N * 4];             /* premultiplied RGBA */
static struct { int n; Image *img; } logos[6];       /* the sizes made so far (one per screen scale and use) */
static int logos_made;

static int b64(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

/* the picture n pixels wide, each pixel the average of what it covers of the 128 (any n, up or down) */
static Image *logo_image(int n) {
    if (n < 4 || n > 4 * LOGO_N) return 0;
    for (int i = 0; i < 6; i++)
        if (logos[i].img && logos[i].n == n) return logos[i].img;
    if (!logos_made) {
        u32 acc = 0;
        int bits = 0, k = 0;
        for (const char *s = logo_b64; *s && k < (int)sizeof logo_src; s++) {
            int v = b64(*s);
            if (v < 0) continue;
            acc = acc << 6 | (u32)v;
            bits += 6;
            if (bits >= 8) { bits -= 8; logo_src[k++] = (u8)(acc >> bits); }
        }
    }
    Image *img = image_new(n, n);
    f32 s = (f32)LOGO_N / n;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            f32 x0 = x * s, x1 = x0 + s, y0 = y * s, y1 = y0 + s, sum[4] = {0}, wsum = 0;
            for (int sy = (int)y0; sy < LOGO_N && sy < y1; sy++) {
                f32 wy = (sy + 1 < y1 ? sy + 1 : y1) - (sy > y0 ? sy : y0);
                for (int sx = (int)x0; sx < LOGO_N && sx < x1; sx++) {
                    f32 w = wy * ((sx + 1 < x1 ? sx + 1 : x1) - (sx > x0 ? sx : x0));
                    const u8 *p = logo_src + (sy * LOGO_N + sx) * 4;
                    for (int c = 0; c < 4; c++) sum[c] += p[c] * w;
                    wsum += w;
                }
            }
            f32 a = wsum > 0 ? sum[3] / wsum : 0;
            u32 px = 0;
            if (a >= 0.5f) {                             /* back to straight alpha, as sprites take it */
                u32 rgb[3];
                for (int c = 0; c < 3; c++) { f32 v = sum[c] / sum[3] * 255 + 0.5f; rgb[c] = v > 255 ? 255 : (u32)v; }
                px = (u32)(a + 0.5f) << 24 | rgb[0] << 16 | rgb[1] << 8 | rgb[2];
            }
            img->px[y * n + x] = px;
        }
    /* a sprite stays on the GPU for good, so a size is kept once made; past six, the oldest slot is
     * reused (its picture left as it is: only a change of screen scale makes a new one) */
    logos[logos_made % 6].n = n;
    logos[logos_made % 6].img = img;
    logos_made++;
    return img;
}

/* the icon with its body (the rounded square, not the margin round it) `body` pixels wide, its left edge at
 * x and its middle at cy; returns where the body ends */
static int logo(int x, int cy, int body) {
    int n = body * 1024 / 824;                       /* the whole picture: macOS's icon grid */
    if (drawing) {
        Image *img = logo_image(n);
        if (img) gfx_sprite(img, x - (n - body) / 2, cy - n / 2);
    }
    return x + body;
}

/* ---------------------------------------------------------------- the backdrop, under panes of glass */

#include "backdrop.c"

static u32 *bd_px;                                   /* the backdrop as last drawn */
static int bd_w, bd_h;
static u32 *bd_new;                                  /* the one being drawn, on threads */
static int bd_nw, bd_nh, bd_busy, bd_left;          /* bd_left: its bands still drawing */
static int win_w, win_h, win_same;                   /* the window's size, and for how many steps it has kept it */
static u32 *gl_px;                                   /* the backdrop with the panes over it: what is blitted */
static int gl_w, gl_h, gl_stale = 1;
static Pane panes[16], laid[16];                     /* the panes the last layout asked for, those in gl_px */
static int npanes, nlaid;

typedef struct { u32 *px; int w, h, y0, y1; } BdBand;
static BdBand bd_bands[16];

static void bd_band(void *arg) {
    BdBand *b = arg;
    backdrop_rows(b->px, b->w, b->h, b->y0, b->y1);
    __atomic_sub_fetch(&bd_left, 1, __ATOMIC_RELEASE);
}

/* a pane of glass over the backdrop: the window's parts are laid out on it (in the layout pass) */
static void pane(int x, int y, int w, int h, int r, u32 color, int alpha) {
    if (drawing || npanes >= 16) return;
    Pane p = {x, y, w, h, r, color, alpha};
    panes[npanes++] = p;
}

static void backdrop_take(void) {
    if (!bd_busy || __atomic_load_n(&bd_left, __ATOMIC_ACQUIRE)) return;
    if (bd_px) plat_free(bd_px, (usize)bd_w * bd_h * 4);
    bd_px = bd_new;
    bd_w = bd_nw;
    bd_h = bd_nh;
    bd_busy = 0;
    gl_stale = 1;
}

/* the backdrop is drawn anew once the window has kept its size a moment, on every core (a band each);
 * the first one, and any under --shot, is waited for */
static void backdrop_update(void) {
    int w = gfx_w, h = gfx_h;
    if (w == win_w && h == win_h) win_same++;
    else { win_w = w; win_h = h; win_same = 0; }
    backdrop_take();
    if (bd_busy || (w == bd_w && h == bd_h) || w <= 0 || h <= 0) return;
    int wait = !bd_px || tough_shot;
    if (!wait && win_same < 8) return;
    bd_new = plat_alloc((usize)w * h * 4);
    if (!bd_new) return;
    bd_nw = w;
    bd_nh = h;
    int n = (int)clamp64(plat_cpu_count(), 1, 16);
    bd_left = n;
    bd_busy = 1;
    for (int i = 0; i < n; i++) {
        BdBand b = {bd_new, w, h, h * i / n, h * (i + 1) / n};
        bd_bands[i] = b;
        if (i == n - 1 || !plat_thread_start(bd_band, &bd_bands[i], 0)) bd_band(&bd_bands[i]);   /* the last one here */
    }
    if (!wait) return;
    while (__atomic_load_n(&bd_left, __ATOMIC_ACQUIRE)) plat_sleep_ms(1);
    backdrop_take();
}

/* the window's bottom layer: the backdrop with its panes, laid again when they or it changed */
static void backdrop_draw(void) {
    int w = gfx_w, h = gfx_h, same = npanes == nlaid && w == gl_w && h == gl_h && !gl_stale;
    for (int i = 0; same && i < npanes; i++) {
        const Pane *a = &panes[i], *b = &laid[i];
        same = a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h && a->r == b->r &&
               a->color == b->color && a->alpha == b->alpha;
    }
    if (!same) {
        if (w != gl_w || h != gl_h) {
            if (gl_px) plat_free(gl_px, (usize)gl_w * gl_h * 4);
            gl_px = plat_alloc((usize)w * h * 4);
            gl_w = gl_px ? w : 0;
            gl_h = gl_px ? h : 0;
        }
        if (gl_px) backdrop_glass(gl_px, w, h, bd_px, bd_w, bd_h, panes, npanes);
        mem_copy(laid, panes, sizeof panes);
        nlaid = npanes;
        gl_stale = 0;
    }
    if (gl_px) gfx_blit(gl_px, gl_w, gl_h, 0, 0);
    else gfx_clear(0x070A12);
}

/* s cut to fit w pixels, with an ellipsis */
static const char *fit(Font *f, f32 pt, const char *s, int w) {
    static char b[1100];
    if (tw(f, pt, s) <= w) return s;
    int n = cps(s);
    while (n > 1) {
        n--;
        const char *e = skip_cps(s, n);
        usize k = (usize)(e - s);
        if (k + 4 >= sizeof b) continue;
        mem_copy(b, s, k);
        mem_copy(b + k, "…", 4);
        if (tw(f, pt, b) <= w) return b;
    }
    return "…";
}

static int in(int x, int y, int w, int h) { return mx >= x && mx < x + w && my >= y && my < y + h; }

static void play_icon(int x, int y, int s, u32 c) {
    for (int i = 0; i < s; i++) {
        int d = i < s / 2 ? i : s - 1 - i;
        gfx_rect(x, y + i, d * 17 / 10 + 1, 1, c);      /* a triangle pointing right */
    }
}

enum { B_PLAIN, B_PRIMARY, B_ON, B_DANGER };

/* a button: drawn when drawing, else 1 if it was clicked */
static int button(int x, int y, int w, int h, const char *label, int style, int enabled, int icon) {
    int hover = enabled && in(x, y, w, h);
    if (!drawing) return enabled && clicked && hover;
    u32 bg = style == B_PRIMARY ? (hover ? 0x4C8DFF : 0x3A7BEA) : style == B_ON ? 0x34405A
           : style == B_DANGER ? (hover ? 0x8E2F35 : 0x6E262B) : hover ? 0x363C49 : 0x2B303B;
    u32 fg = !enabled ? 0x5D6575 : style == B_ON ? 0x9CC2FF : 0xE6E8EE;
    if (!enabled) bg = 0x23262E;
    rrect(x, y, w, h, R(6), bg);
    int lw = tw(ui_font, 13, label), iw = icon ? R(10) + R(7) : 0;
    int tx = x + (w - lw - iw) / 2;
    if (icon == 1) play_icon(tx, y + (h - R(10)) / 2, R(10), fg);
    if (icon == 2) gfx_rect(tx, y + (h - R(9)) / 2, R(9), R(9), fg);
    if (icon == 3) {                                 /* a phone: its outline, a light for the screen's top */
        int pw = R(8), ph = R(13), px = tx + R(1), py = y + (h - ph) / 2;
        rrect(px, py, pw, ph, R(2), fg);
        rrect(px + R(1.5f), py + R(1.5f), pw - R(3), ph - R(3), R(1), bg);
        gfx_rect(px + pw / 2 - R(1), py + R(2.5f), R(2), R(1), fg);
    }
    text(ui_font, 13, tx + iw, y, h, label, fg);
    return 0;
}

static int bw(const char *label, int icon) { return tw(ui_font, 13, label) + R(28) + (icon ? R(17) : 0); }

/* a row of choices; returns the one clicked, or -1 */
static int choice(int x, int y, int h, const char *const *labels, int n, int cur, int *end) {
    int hit = -1;
    for (int i = 0; i < n; i++) {
        int w = tw(ui_font, 12.5f, labels[i]) + R(22);
        int hover = in(x, y, w, h);
        if (!drawing && clicked && hover) hit = i;
        if (drawing) {
            rrect(x, y, w, h, R(5), i == cur ? 0x34405A : hover ? 0x2F3441 : 0x252932);
            text(ui_font, 12.5f, x + R(11), y, h, labels[i], i == cur ? 0x9CC2FF : 0xAEB6C4);
        }
        x += w + R(3);
    }
    *end = x;
    return hit;
}

/* ---------------------------------------------------------------- the window */

static int side_scroll, last_click_row = -1;
static i64 last_click_t;
static int hit_n, hit_y0[512], hit_y1[512], hit_i[512];   /* the log's lines as last drawn */

static u32 dot_color(const Project *p) {
    if (p == build_of || p->job[JOB_APK].state == JOB_RUNNING) return (plat_now_us() / 400000) & 1 ? 0xE3B341 : 0x9A7A2A;
    if (p == run_of) return 0x4CC38A;
    if (p->last == 2) return 0xFF7B72;
    return 0;
}

/* ---------------------------------------------------------------- the last frame played */

/* a BMP the engine wrote (--lastframe): 24- or 32-bit, bottom-up; at its own size, or averaged down to w x h */
static Image *bmp_image(const char *path, int w, int h) {
    usize size = 0;
    u8 *b = plat_read_file(path, &size);
    if (!b) return 0;
    Image *img = 0;
    u32 off = size >= 54 ? *(u32 *)(b + 10) : 0;
    i32 sw = size >= 54 ? *(i32 *)(b + 18) : 0, sh = size >= 54 ? *(i32 *)(b + 22) : 0;
    int bpp = size >= 54 ? *(u16 *)(b + 28) : 0, k = bpp / 8;
    usize row = ((usize)sw * (usize)k + 3) & ~(usize)3;
    if (b[0] == 'B' && b[1] == 'M' && (k == 3 || k == 4) && sw > 0 && sh > 0 && sw <= 4096 && sh <= 4096 &&
        off + row * (usize)sh <= size) {
        if (w <= 0) { w = sw; h = sh; }
        img = image_new(w, h);
        img->opaque = 1;
        for (int y = 0; y < h; y++) {
            int y0 = (int)((i64)y * sh / h), y1 = (int)max64((i64)(y + 1) * sh / h, y0 + 1);
            for (int x = 0; x < w; x++) {
                int x0 = (int)((i64)x * sw / w), x1 = (int)max64((i64)(x + 1) * sw / w, x0 + 1);
                u32 r = 0, g = 0, bl = 0, n = 0;
                for (int yy = y0; yy < y1; yy++) {
                    const u8 *s = b + off + (usize)(sh - 1 - yy) * row;
                    for (int xx = x0; xx < x1; xx++) { bl += s[xx * k]; g += s[xx * k + 1]; r += s[xx * k + 2]; n++; }
                }
                img->px[y * w + x] = 0xFF000000u | (r / n) << 16 | (g / n) << 8 | (bl / n);
            }
        }
    }
    plat_free(b, size + 1);
    return img;
}

/* a new frame since it was read: read again (the old pictures stay in the atlas until it starts over) */
static void pic_check(Project *p) {
    i64 t = sys_mtime(p->shot);
    if (!t || t == p->pic_t) return;
    p->pic_t = t;
    Image *a = bmp_image(p->shot, 0, 0);
    if (a) { image_free(p->pic); p->pic = a; }       /* never drawn itself: the copies below are */
}

/* the part (sx, sy, sw, sh) of src at w x h: averaged down, or smoothly up (bilinear); darkened if dim */
static Image *part_copy(const Image *src, int sx, int sy, int sw, int sh, int w, int h, int dim) {
    Image *img = image_new(w, h);
    img->opaque = 1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u32 r = 0, g = 0, b = 0;
            if (w <= sw && h <= sh) {
                int x0 = sx + (int)((i64)x * sw / w), x1 = sx + (int)max64((i64)(x + 1) * sw / w, (i64)x * sw / w + 1);
                int y0 = sy + (int)((i64)y * sh / h), y1 = sy + (int)max64((i64)(y + 1) * sh / h, (i64)y * sh / h + 1);
                u32 n = 0;
                for (int yy = y0; yy < y1; yy++)
                    for (int xx = x0; xx < x1; xx++) { u32 c = src->px[yy * src->w + xx]; r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; n++; }
                r /= n; g /= n; b /= n;
            } else {
                f32 fx = ((f32)x + 0.5f) * sw / w - 0.5f, fy = ((f32)y + 0.5f) * sh / h - 0.5f;
                int ix = (int)clamp64((i64)fx, 0, sw - 1), iy = (int)clamp64((i64)fy, 0, sh - 1);
                int jx = ix + 1 < sw ? ix + 1 : ix, jy = iy + 1 < sh ? iy + 1 : iy;
                f32 ax = fx - (f32)ix, ay = fy - (f32)iy;
                if (ax < 0) ax = 0;
                if (ay < 0) ay = 0;
                const u32 *q0 = src->px + (sy + iy) * src->w + sx, *q1 = src->px + (sy + jy) * src->w + sx;
                u32 c00 = q0[ix], c10 = q0[jx], c01 = q1[ix], c11 = q1[jx];
                for (int k = 16; k >= 0; k -= 8) {
                    f32 v = ((c00 >> k & 255) * (1 - ax) + (c10 >> k & 255) * ax) * (1 - ay) + ((c01 >> k & 255) * (1 - ax) + (c11 >> k & 255) * ax) * ay;
                    u32 q = (u32)(v + 0.5f);
                    if (k == 16) r = q; else if (k == 8) g = q; else b = q;
                }
            }
            if (dim) { r = r * 2 / 5; g = g * 2 / 5; b = b * 2 / 5; }
            img->px[y * w + x] = 0xFF000000u | r << 16 | g << 8 | b;
        }
    return img;
}

/* The picture in a frame of w x h, its shape kept. Nearly the frame's shape: it fills the frame, and what
 * hangs over is cut. Another shape (an upright phone game in the wide frame): the whole picture, as large as
 * fits, in the middle, over a dark and blurred fill of itself. */
static Image *framed_copy(const Image *src, int w, int h, int dim) {
    i64 pw = (i64)src->w * h, fw = (i64)src->h * w;          /* pw > fw: the picture is wider than the frame */
    int cw = src->w, ch = src->h;                            /* the part of the picture that has the frame's shape */
    if (pw > fw) cw = (int)max64((i64)src->h * w / h, 1); else ch = (int)max64((i64)src->w * h / w, 1);
    int cx = (src->w - cw) / 2, cy = (src->h - ch) / 2;
    if (pw * 100 <= fw * 118 && fw * 100 <= pw * 118) return part_copy(src, cx, cy, cw, ch, w, h, dim);
    Image *tiny = part_copy(src, cx, cy, cw, ch, (int)max64(w / 24, 2), (int)max64(h / 24, 2), 1);
    Image *out = part_copy(tiny, 0, 0, tiny->w, tiny->h, w, h, 1);        /* blurred by being made small, then large */
    image_free(tiny);
    int dw = w, dh = h;
    if (pw > fw) dh = (int)max64((i64)w * src->h / src->w, 1); else dw = (int)max64((i64)h * src->w / src->h, 1);
    Image *in = part_copy(src, 0, 0, src->w, src->h, dw, dh, dim);
    int ox = (w - dw) / 2, oy = (h - dh) / 2;
    for (int y = 0; y < dh; y++) mem_copy(out->px + (oy + y) * w + ox, in->px + y * dw, (usize)dw * 4);
    for (int y = 0; y < dh; y++) {                           /* a hairline each side, so its edge reads against the fill */
        if (ox > 0) out->px[(oy + y) * w + ox - 1] = 0xFF2A2F3A;
        if (ox + dw < w) out->px[(oy + y) * w + ox + dw] = 0xFF2A2F3A;
    }
    image_free(in);
    return out;
}

/* "2 h ago · 23 min" */
static void when_text(char *d, usize cap, const Project *p) {
    d[0] = 0;
    if (!p->played) { scpy(d, cap, W_(T_NOT_PLAYED)); return; }
    i64 a = sys_now() - p->played;
    if (a < 90) scat(d, cap, W_(T_JUST_NOW));
    else {
        i64 v = a < 5400 ? (a + 30) / 60 : a < 129600 ? (a + 1800) / 3600 : (a + 43200) / 86400;
        scat(d, cap, str_int(v)); scat(d, cap, " ");
        scat(d, cap, W_(a < 5400 ? T_MIN_AGO : a < 129600 ? T_H_AGO : T_DAYS_AGO));
    }
    scat(d, cap, " · ");
    if (p->play_secs >= 60) { scat(d, cap, str_int((p->play_secs + 30) / 60)); scat(d, cap, " "); scat(d, cap, W_(T_MIN)); }
    else { scat(d, cap, str_int(p->play_secs)); scat(d, cap, " "); scat(d, cap, W_(T_SECS)); }
}

/* the picture in a frame, made at the size shown, darkened if dim; or the quiet
 * placeholder. The copies are made again only when the size, the frame or dim change. */
static void picture(Project *p, int x, int y, int w, int h, int dim) {
    rrect(x - R(1), y - R(1), w + R(2), h + R(2), R(7), 0x2A2F3A);
    if (p->pic && w > 0 && h > 0) {
        if (!p->shown || p->shown_w != w || p->shown_h != h || p->shown_dim != dim || p->shown_t != p->pic_t) {
            image_free(p->shown);                  /* last drawn in a frame already shown */
            p->shown = framed_copy(p->pic, w, h, dim);
            p->shown_w = w; p->shown_h = h; p->shown_dim = dim; p->shown_t = p->pic_t;
        }
        gfx_sprite(p->shown, x, y);
        return;
    }
    rrect(x, y, w, h, R(6), 0x0B0F18);                   /* never played: the cube, faint, and a word */
    int body = (int)min64(h / 3, R(64));
    if (body > R(18)) logo(x + (w - body) / 2, y + h / 2 - (h > R(80) ? R(12) : 0), body);
    if (h > R(80)) {
        const char *s = W_(T_NOT_PLAYED);
        text(ui_font, 13, x + (w - tw(ui_font, 13, s)) / 2, y + h / 2 + body / 2, R(22), s, 0x5D6575);
        (void)p;
    }
}

/* a new icon since it was read (or the first look at it): read again */
static void icon_check(Project *p) {
    i64 t = p->icon[0] ? sys_mtime(p->icon) : 0;
    if (!t || t == p->icon_t) return;
    p->icon_t = t;
    usize size = 0;
    u8 *b = plat_read_file(p->icon, &size);
    if (!b) return;
    Image *a = png_read(b, size);
    if (a) { image_free(p->icon_pic); p->icon_pic = a; }
    plat_free(b, size + 1);
}

/* the icon n x n, each pixel the average of what it covers (weighted by alpha), its corners rounded: one that
 * fills its square, as the stores ask for it, then looks like one drawn rounded */
static Image *icon_copy(const Image *src, int n) {
    Image *img = image_new(n, n);
    f32 r = n * 0.2f;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int x0 = (int)((i64)x * src->w / n), x1 = (int)max64((i64)(x + 1) * src->w / n, x0 + 1);
            int y0 = (int)((i64)y * src->h / n), y1 = (int)max64((i64)(y + 1) * src->h / n, y0 + 1);
            u64 cr = 0, cg = 0, cb = 0, ca = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    u32 c = src->px[yy * src->w + xx], a = c >> 24;
                    cr += (c >> 16 & 255) * a; cg += (c >> 8 & 255) * a; cb += (c & 255) * a; ca += a;
                }
            int inside = 0;                          /* of 16 points in the pixel, those inside the rounded square */
            for (int k = 0; k < 16; k++) {
                f32 fx = x + (k % 4 + 0.5f) / 4, fy = y + (k / 4 + 0.5f) / 4;
                f32 dx = fx < r ? r - fx : fx > n - r ? fx - (n - r) : 0, dy = fy < r ? r - fy : fy > n - r ? fy - (n - r) : 0;
                inside += dx * dx + dy * dy <= r * r;
            }
            u32 a = (u32)(ca * (u32)inside / ((u64)(x1 - x0) * (u64)(y1 - y0) * 16));
            img->px[y * n + x] = a ? a << 24 | (u32)(cr / ca) << 16 | (u32)(cg / ca) << 8 | (u32)(cb / ca) : 0;
        }
    return img;
}

/* the game's icon n x n; the engine's cube for a game without one */
static void game_icon(Project *p, int x, int y, int n) {
    if (!p->icon_pic || n < 1) { logo(x, y + n / 2, n); return; }
    if (!p->icon_shown || p->icon_n != n || p->icon_shown_t != p->icon_t) {
        image_free(p->icon_shown);                       /* last drawn in a frame already shown */
        p->icon_shown = icon_copy(p->icon_pic, n);
        p->icon_n = n;
        p->icon_shown_t = p->icon_t;
    }
    gfx_sprite(p->icon_shown, x, y);
}

static void sidebar(int x, int y, int w, int h) {
    pane(x, y, w, h, 0, 0x0C0F17, 205);
    int row = R(30), grow = R(50), head = R(30), cy = y + R(8) - side_scroll;
    int total = R(16) + head * 2 + row * nexamples + grow * (nproj - nexamples) + R(44);
    if (!drawing && in(x, y, w, h) && wheel) side_scroll -= wheel * R(40);
    side_scroll = (int)clamp64(side_scroll, 0, max64(total - h, 0));
    for (int i = 0; i <= nproj; i++) {
        if (i == 0 || i == nexamples) {              /* a section's title */
            if (drawing && cy + head > y && cy < y + h)
                text(ui_bold, 11, x + R(18), cy + R(6), head - R(6), W_(i == 0 && nexamples ? T_EXAMPLES : T_GAMES), 0x7D8697);
            cy += head;
            if (i == nexamples && nexamples == nproj && drawing && cy < y + h)
                text(ui_font, 12, x + R(18), cy, row, fit(ui_font, 12, W_(T_NONE), w - R(30)), 0x5D6575);
            if (i == nexamples && nexamples == nproj) cy += row;
        }
        if (i == nproj) break;
        Project *p = proj[i];
        int rh = p->example ? row : grow, ry = cy;
        cy += rh;
        if (ry + rh <= y || ry >= y + h) continue;
        int hover = in(x + R(8), ry, w - R(16), rh) && my >= y && my < y + h;
        if (!drawing && clicked && hover) {
            i64 now = plat_now_us();
            if (last_click_row == i && now - last_click_t < 400000) start_run(p);   /* double click: play */
            last_click_row = i;
            last_click_t = now;
            if (sel != i) { sel = i; save_config(); }
        }
        if (drawing) {
            if (i == sel || hover) rrect(x + R(8), ry, w - R(16), rh, R(6), i == sel ? 0x2D3546 : 0x232832);
            u32 dc = dot_color(p);
            u32 fg = i == sel ? 0xFFFFFF : p->built ? 0xC9D1D9 : 0x8B949E;
            if (p->example) text(i == sel ? ui_bold : ui_font, 13.5f, x + R(20), ry, rh, fit(ui_font, 13.5f, p->name, w - R(56)), fg);
            else {                                   /* a game: its icon, its name, when it was played */
                int n = R(36), px = x + R(16), tx = px + n + R(10);
                game_icon(p, px, ry + (rh - n) / 2, n);
                text(i == sel ? ui_bold : ui_font, 13.5f, tx, ry + R(6), R(20), fit(ui_font, 13.5f, p->name, x + w - tx - R(30)), fg);
                char s[96];
                when_text(s, sizeof s, p);
                text(ui_font, 11.5f, tx, ry + R(25), R(18), fit(ui_font, 11.5f, s, x + w - tx - R(30)), 0x6E7787);
            }
            if (dc) gfx_circle(x + w - R(24), ry + rh / 2, R(3.5f), dc);
        }
    }
    int ay = cy + R(10);
    if (ay < y + h) {
        int bx = x + R(12), bwid = w - R(24);
        if (button(bx, ay, bwid, R(30), W_(T_ADD), B_PLAIN, root[0] != 0, 0)) {
            char dir[1024], src[1100];
            if (sys_pick_folder(W_(T_PICK_GAME), dir, sizeof dir)) {
                if (!main_file(dir, src, sizeof src)) say(W_(T_NO_MAIN));
                else {
                    int dup = 0;
                    for (int k = 0; k < nadded; k++) dup |= seq(added[k], dir);
                    if (!dup && nadded < MAXADDED) scpy(added[nadded++], sizeof added[0], dir);
                    scpy(want_sel, sizeof want_sel, src);
                    sel = -1;
                    scan();
                    save_config();
                }
            }
            input_release_all();
        }
    }
}

static void remove_added(Project *p) {
    for (int k = 0; k < nadded; k++)
        if (seq(added[k], p->dir)) {
            for (int j = k + 1; j < nadded; j++) scpy(added[j - 1], sizeof added[0], added[j]);
            nadded--;
            break;
        }
    sel = -1;
    want_sel[0] = 0;
    scan();
    save_config();
}

static void copy_log(const Log *g) {
    usize size = g->used + 2;
    char *t = plat_alloc(size), *o = t;
    for (int i = 0; i < g->n; i++) {
        mem_copy(o, g->text + g->lines[i].off, g->lines[i].len);
        o += g->lines[i].len;
        *o++ = '\n';
    }
    *o = 0;
    sys_copy(t);
    plat_free(t, size);
    say(W_(T_COPIED));
}

static void log_view(Project *p, int x, int y, int w, int h) {
    Log *g = &p->log;
    pane(x, y, w, h, R(8), 0x07090F, 215);
    f32 px = 12.5f * u;
    Font *f = mono;
    int cw = f ? (int)(text_widthf(f, px, "0", 0) + 0.5f) : R(5);
    if (cw < 1) cw = 1;
    int lh = (int)(px * 1.55f), pad = R(12);
    int cols = (int)max64((w - 2 * pad) / cw, 10);
    int top = y + R(8), bottom = y + h - R(8);
    if (!drawing && in(x, y, w, h) && wheel) {
        g->scroll += wheel * 3;
        g->scroll = (int)clamp64(g->scroll, 0, max64(g->n - 1, 0));
    }
    if (!drawing) {                                  /* a click on an error: the file, at that line */
        if (clicked && in(x, y, w, h))
            for (int k = 0; k < hit_n; k++)
                if (my >= hit_y0[k] && my < hit_y1[k] && hit_i[k] < g->n) {
                    char file[1100];
                    int line, col;
                    if (location(g->text + g->lines[hit_i[k]].off, file, sizeof file, &line, &col)) sys_edit(file, line, col);
                }
    }
    if (!drawing && g->scroll > 0 && clicked && in(x + w - R(130), y + h - R(40), R(120), R(28))) g->scroll = 0;
    if (!drawing) return;
    if (g->n == 0 && g->npart == 0) {
        const char *e = W_(T_EMPTY);
        text(ui_font, 13, x + (w - tw(ui_font, 13, e)) / 2, y, h, e, 0x5D6575);
        hit_n = 0;
        return;
    }
    static char seg[4096];
    int cy = bottom;
    hit_n = 0;
    int i = g->n - 1 - g->scroll;
    if (g->scroll == 0 && g->npart > 0) {            /* the line still being written */
        g->part[g->npart] = 0;
        int r = rows_of(cps(g->part), cols);
        cy -= r * lh;
        const char *s = g->part;
        for (int k = 0; k < r && *s; k++) {
            const char *e = skip_cps(s, k ? cols - 2 : cols);
            usize n = (usize)(e - s);
            mem_copy(seg, s, n);
            seg[n] = 0;
            if (cy + k * lh >= top) text(f, 12.5f, x + pad + (k ? 2 * cw : 0), cy + k * lh, lh, seg, kind_color[K_TEXT]);
            s = e;
        }
    }
    for (; i >= 0 && cy > top; i--) {
        const char *s = g->text + g->lines[i].off;
        int kind = g->lines[i].kind;
        int r = rows_of(cps(s), cols);
        cy -= r * lh;
        int loc = kind == K_ERROR || kind == K_WARN || kind == K_NOTE;
        if (loc && my >= cy && my < cy + r * lh && in(x, y, w, h) && s[0] == '/')
            rrect(x + R(4), (int)max64(cy, top), w - R(8), (int)min64(r * lh, cy + r * lh - top), R(4), 0x1B2232);
        if (hit_n < 512) { hit_y0[hit_n] = cy; hit_y1[hit_n] = cy + r * lh; hit_i[hit_n] = i; hit_n++; }
        u32 c = kind_color[kind];
        for (int k = 0; k < r; k++) {
            const char *e = skip_cps(s, k ? cols - 2 : cols);
            usize n = (usize)(e - s);
            if (n >= sizeof seg) n = sizeof seg - 1;
            mem_copy(seg, s, n);
            seg[n] = 0;
            if (cy + k * lh >= top && seg[0]) text(f, 12.5f, x + pad + (k ? 2 * cw : 0), cy + k * lh, lh, seg, c);
            s = e;                                   /* what wraps is indented */
        }
    }
    if (g->scroll > 0) {                             /* back in the log: the way to its end */
        int bx = x + w - R(130), by = y + h - R(40);
        rrect(bx, by, R(120), R(28), R(14), in(bx, by, R(120), R(28)) ? 0x4C8DFF : 0x3A7BEA);
        const char *t = W_(T_TO_END);
        text(ui_font, 12, bx + (R(120) - tw(ui_font, 12, t)) / 2, by, R(28), t, 0xFFFFFF);
    }
}

/* the first error in a log: its line */
static const char *first_error(const Log *g) {
    for (int i = 0; i < g->n; i++) if (g->lines[i].kind == K_ERROR) return g->text + g->lines[i].off;
    return 0;
}

/* ---------------------------------------------------------------- run as a device: the list in its own window
 * "Run as a device" starts this program again with --pick-device: the list of phones and tablets opens in a
 * window of its own (see "the device list" below). What it is for, and the answer, pass through device.txt in
 * the launcher's folder: "game <name>", "held l|p", "last <id>" go in; "pick <id> l|p" comes back, or nothing
 * (Esc, the window closed). The game then runs with the engine's --device=, built for this launcher's own CPU. */

static char pick_path[1100];

/* how the game is held, as its build script tells Android (--orientation, -Orientation): 1 sideways, 0 upright,
 * -1 when it does not say */
static int game_held(const Project *p) {
    static const char *const scripts[2] = {"build.sh", "build.ps1"};
    for (int k = 0; k < 2; k++) {
        char f[1100];
        join(f, sizeof f, p->dir, scripts[k]);
        usize size = 0;
        char *t = plat_read_file(f, &size);
        if (!t) continue;
        int at = str_find(t, "-orientation"), held = -1;
        if (at < 0) at = str_find(t, "-Orientation");
        if (at >= 0) {
            const char *q = t + at + 12;
            while (*q == ' ' || *q == '=' || *q == '"' || *q == '\'') q++;
            char word[48];
            int n = 0;
            while (q[n] && q[n] != ' ' && q[n] != '"' && q[n] != '\'' && q[n] != '\n' && n < 47) { word[n] = q[n]; n++; }
            word[n] = 0;
            held = has(word, "andscape") ? 1 : has(word, "ortrait") ? 0 : -1;
        }
        plat_free(t, size + 1);
        if (held >= 0) return held;
    }
    return -1;
}

static void open_picker(Project *p) {
    if (pick_p) { say(W_(T_PICK_OPEN)); return; }
    int held = game_held(p);
    char t[512] = "game ";
    scat(t, sizeof t, p->name);
    scat(t, sizeof t, (held >= 0 ? held : last_held) ? "\nheld l\n" : "\nheld p\n");
    if (last_dev[0]) { scat(t, sizeof t, "last "); scat(t, sizeof t, last_dev); scat(t, sizeof t, "\n"); }
    sys_mkdirs(cfg_dir);
    plat_write_file(pick_path, t, str_len(t));
    const char *argv[3] = {sys_exe_path(), "--pick-device", 0};
    pick_p = proc_start(argv, cfg_dir);
    if (!pick_p) { say(W_(T_NO_START)); return; }
    pick_of = p;
}

/* the list's window closed: what was chosen, run */
static void pick_check(void) {
    if (!pick_p) return;
    char buf[1024];
    while (proc_read(pick_p, buf, sizeof buf) > 0) {}
    int code;
    if (!proc_done(pick_p, &code)) return;
    proc_free(pick_p);
    pick_p = 0;
    Project *p = pick_of;
    pick_of = 0;
    usize size = 0;
    char *t = plat_read_file(pick_path, &size);
    if (!t) return;
    if (starts(t, "pick ")) {
        char id[64];
        int k = 0;
        while (t[5 + k] && t[5 + k] != ' ' && t[5 + k] != '\n' && k < 63) { id[k] = t[5 + k]; k++; }
        id[k] = 0;
        int held = t[5 + k] == ' ' && t[6 + k] == 'l';
        if (device_find(id)) {
            scpy(last_dev, sizeof last_dev, id);
            last_held = held;
            save_config();
            char dev[96];
            scpy(dev, sizeof dev, id);
            scat(dev, sizeof dev, held ? ",landscape" : ",portrait");
            if (p && !build_p) start_run_as(p, dev);
            else if (p) say(W_(T_BUSY));
        }
    }
    plat_free(t, size + 1);
}

#include "mobile.h"

static void main_panel(int x, int y, int w, int h) {
    pane(x, y, w, h, 0, 0x080B12, 110);
    if (sel < 0 || sel >= nproj) return;
    Project *p = proj[sel];
    int pad = R(22);
    int cx = x + pad, cw = w - 2 * pad;
    int apk_on = job_active(p, JOB_APK);
    char apk_label[96];
    scpy(apk_label, sizeof apk_label, APK_LABEL);
    if (apk_on) job_text(apk_label, sizeof apk_label, p);
    int mw = bw(MOBILE_TITLE, 3), aw = (int)max64(bw(APK_LABEL, 0), bw(apk_label, 0));
    int head = cw - mw - aw - R(24);
    if (drawing) {
        int e = text(ui_bold, 21, cx, y + R(14), R(30), fit(ui_bold, 21, p->name, max64(R(40), head - (head > R(220) && !p->built ? R(116) : 0))), 0xFFFFFF);
        if (!p->built && head > R(220)) text(ui_font, 12, e + R(12), y + R(16), R(30), W_(T_NOT_BUILT), 0x7D8697);
        text(ui_font, 12, cx, y + R(44), R(18), fit(ui_font, 12, shown(p->src), cw), 0x7D8697);
    }
    if (button(cx + cw - mw - aw - R(8), y + R(12), aw, R(30), apk_label, apk_on ? B_ON : B_PLAIN, 1, 0) && !apk_on)
        job_add(p, JOB_APK);                         /* in the background: the rest of the window goes on */
    if (button(cx + cw - mw, y + R(12), mw, R(30), MOBILE_TITLE, mobile.game ? B_ON : B_PLAIN, 1, 3)) {
        if (batch.active) batch.open = 1;            /* the phones are busy with the update: its list */
        else if (mobile.game) mobile.hidden = 0;     /* the install that goes on behind the window */
        else { mobile.game = p; usb_scan(); }
        return;
    }
    int by = y + R(76), bh = R(34), bx = cx;
    int busy_build = build_p != 0, mine = build_of == p || run_of == p || later.p == p || apk_on;
    const char *l;
    l = W_(p->fresh ? T_PLAY : T_BUILD_PLAY);        /* what Enter does: play, building first if it must */
    if (button(bx, by, bw(l, 1), bh, l, B_PRIMARY, !busy_build, 1)) start_run(p);
    bx += bw(l, 1) + R(8);
    /* as a phone or tablet: the list opens in its own window; its short name when the row would not fit */
    int row = bx - cx + bw(W_(T_BUILD), 0) + bw(W_(T_STOP), 2) + bw(W_(p->show_log ? T_HIDE_LOG : T_LOG), 0) + R(24);
    l = W_(row + bw(W_(T_DEVICE), 3) <= cw ? T_DEVICE : T_DEVICE_SHORT);
    if (button(bx, by, bw(l, 3), bh, l, B_PLAIN, !busy_build && !pick_p, 3)) open_picker(p);
    bx += bw(l, 3) + R(8);
    l = W_(T_BUILD);
    if (button(bx, by, bw(l, 0), bh, l, B_PLAIN, !busy_build, 0)) start_build(p, 0);
    bx += bw(l, 0) + R(8);
    l = W_(T_STOP);
    if (button(bx, by, bw(l, 2), bh, l, B_DANGER, mine, 2)) stop(p);
    bx += bw(l, 2) + R(8);
    l = W_(p->show_log ? T_HIDE_LOG : T_LOG);
    if (button(bx, by, bw(l, 0), bh, l, p->show_log ? B_ON : B_PLAIN, 1, 0)) p->show_log = !p->show_log;

    int oy = by + bh + R(12), oh = R(28), ox = cx, end;
    if (drawing) ox = text(ui_font, 12.5f, ox, oy, oh, W_(T_TARGET), 0x7D8697) + R(8);
    else ox += tw(ui_font, 12.5f, W_(T_TARGET)) + R(8);
    static const char *const tl[] = {"arm64", "x64"};
    int c = choice(ox, oy, oh, tl, 2, target_x64, &end);
    if (c >= 0 && c != target_x64) { target_x64 = c; save_config(); }
    ox = end + R(18);
    if (drawing) ox = text(ui_font, 12.5f, ox, oy, oh, W_(T_RENDER), 0x7D8697) + R(8);
    else ox += tw(ui_font, 12.5f, W_(T_RENDER)) + R(8);
    const char *rl[] = {"GPU", "CPU", W_(T_NO_GPU)};
    c = choice(ox, oy, oh, rl, 3, renderer, &end);
    if (c >= 0 && c != renderer) { renderer = c; save_config(); }
#if defined(__APPLE__)                               /* a .app bundle: a Mac's own */
    ox = end + R(18);
    const char *al[] = {W_(T_APP)};
    c = choice(ox, oy, oh, al, 1, make_app ? 0 : -1, &end);
    if (c == 0) { make_app = !make_app; save_config(); }
#endif

    int ty = oy + oh + R(14), th = R(26), tx = cx + cw;   /* the tools, from the right */
    const char *tools[5] = {p->show_log ? W_(T_CLEAR) : 0, p->show_log ? W_(T_COPY) : 0, W_(T_TERMINAL), W_(T_FINDER),
                            p->added ? W_(T_REMOVE) : 0};
    for (int i = 0; i < 5; i++) {
        if (!tools[i]) continue;
        int wdt = tw(ui_font, 13, tools[i]) + R(22);
        tx -= wdt;
        if (button(tx, ty, wdt, th, tools[i], B_PLAIN, 1, 0)) {
            if (i == 0) { log_free(&p->log); }
            if (i == 1) copy_log(&p->log);
            if (i == 2) sys_terminal(p->dir);
            if (i == 3) { char exe[1200]; exe_of(p, exe, sizeof exe); sys_reveal(sys_exists(exe) ? exe : p->src); }
            if (i == 4) { if (!project_held(p)) { remove_added(p); return; } }
        }
        tx -= R(6);
    }
    if (drawing && p->errors + p->warnings > 0 && build_of != p) {
        char s[128] = "";
        if (p->errors) count_text(s, sizeof s, p->errors, T_ERROR, T_ERRORS);
        if (p->errors && p->warnings) scat(s, sizeof s, "   ");
        if (p->warnings) count_text(s, sizeof s, p->warnings, T_WARNING, T_WARNINGS);
        text(ui_font, 12.5f, cx, ty, th, s, p->errors ? 0xFF7B72 : 0xE3B341);
    }
    int ly = ty + th + R(10), lh = y + h - ly - R(14);
    if (p->show_log || p->example) { log_view(p, cx, ly, cw, lh); return; }   /* an example: its log, as before */
    /* a game: its last frame, large; while it builds, how far; when the build failed, what to do */
    int caption = R(26), ph = (int)min64(lh - caption, cw * 9 / 16), pw = ph * 16 / 9;
    if (ph < R(60)) { log_view(p, cx, ly, cw, lh); return; }
    int px = cx + (cw - pw) / 2, py = ly;
    int building = build_of == p, failed = !building && p->last == 2;
    if (drawing) picture(p, px, py, pw, ph, building || failed);
    if (building) {                                  /* a card over the picture: the build, how far it has come */
        int kw = (int)min64(pw - R(40), R(420)), kh = R(96), kx = px + (pw - kw) / 2, ky = py + (ph - kh) / 2;
        f32 secs = (f32)(plat_now_us() - build_t0) / 1e6f;
        if (drawing) {
            rrect(kx, ky, kw, kh, R(10), 0x0C1019);
            char s[160];
            scpy(s, sizeof s, W_(T_BUILDING)); scat(s, sizeof s, " · "); scat(s, sizeof s, str_int((i64)secs)); scat(s, sizeof s, " ");
            scat(s, sizeof s, W_(T_SECS));
            if (p->build_secs > 0) { scat(s, sizeof s, " / "); scat(s, sizeof s, W_(T_ABOUT)); scat(s, sizeof s, " ");
                                     scat(s, sizeof s, str_int(p->build_secs)); scat(s, sizeof s, " "); scat(s, sizeof s, W_(T_SECS)); }
            text(ui_bold, 14, kx + R(18), ky + R(12), R(24), s, 0xE3B341);
            int bx2 = kx + R(18), bw2 = kw - R(36), by2 = ky + R(44);
            rrect(bx2, by2, bw2, R(6), R(3), 0x252932);
            if (p->build_secs > 0) {
                f32 fr = secs / (f32)p->build_secs;
                rrect(bx2, by2, (int)(bw2 * (fr < 0.97f ? fr : 0.97f)) + R(6), R(6), R(3), 0xE3B341);
            } else {                                 /* never built here: a light running along */
                f32 ph2 = secs * 0.4f - (f32)(int)(secs * 0.4f), tri = ph2 < 0.5f ? ph2 * 2 : 2 - ph2 * 2;   /* back and forth */
                int sw = bw2 / 4, sx = bx2 + (int)((bw2 - sw) * tri);
                rrect(sx, by2, sw, R(6), R(3), 0xE3B341);
            }
            const char *last = p->log.n ? p->log.text + p->log.lines[p->log.n - 1].off : "";
            text(mono ? mono : ui_font, 11.5f, kx + R(18), ky + R(60), R(22), fit(mono ? mono : ui_font, 11.5f, last, kw - R(36)), 0x8B949E);
        }
    } else if (failed) {                             /* plain words, and the first error to click: where, then what */
        int kw = (int)min64(pw - R(40), R(560)), kh = R(126), kx = px + (pw - kw) / 2, ky = py + (ph - kh) / 2;
        const char *e = first_error(&p->log), *what = e;
        char file[1100], where[160] = "";
        int line = 0, col = 0, at = e && location(e, file, sizeof file, &line, &col);
        if (at) {                                    /* "main.c:5:28", and the words after "error:" */
            scpy(where, sizeof where, base_name(file));
            scat(where, sizeof where, ":");
            scat(where, sizeof where, str_int(line));
            if (col) { scat(where, sizeof where, ":"); scat(where, sizeof where, str_int(col)); }
            int k = str_find(e, "error:");
            what = k >= 0 ? e + k + 6 : e;
            while (*what == ' ') what++;
        }
        if (drawing) {
            Font *m = mono ? mono : ui_font;
            rrect(kx, ky, kw, kh, R(10), 0x160B0D);
            text(ui_bold, 14, kx + R(18), ky + R(12), R(24), W_(T_BUILD_FAIL), 0xFF7B72);
            text(ui_font, 12.5f, kx + R(18), ky + R(38), R(22), fit(ui_font, 12.5f, W_(T_FAILED_HELP), kw - R(36)), 0xC9D1D9);
            if (at) text(m, 11.5f, kx + R(18), ky + R(66), R(24), fit(m, 11.5f, where, kw - R(36)), 0xFF7B72);
            if (e) text(m, 11.5f, kx + R(18), ky + R(at ? 88 : 66), R(24), fit(m, 11.5f, what, kw - R(36)), at ? 0xE6EDF3 : 0xFF7B72);
        } else if (at && clicked && in(kx, ky + R(62), kw, R(54))) sys_edit(file, line, col);
    }
    if (drawing) {                                   /* under it: when it was played, and for how long */
        char s[160];
        if (p->played) { scpy(s, sizeof s, W_(T_LAST_PLAYED)); scat(s, sizeof s, ": "); }
        else s[0] = 0;
        char wt[96];
        when_text(wt, sizeof wt, p);
        scat(s, sizeof s, wt);
        if (!building) { scat(s, sizeof s, "   ·   "); scat(s, sizeof s, W_(T_PLAY_HINT)); }
        text(ui_font, 12, px, py + ph + R(4), caption - R(4), fit(ui_font, 12, s, pw), 0x7D8697);
    }
}

static void top_bar(int w, int h) {
    pane(0, 0, w, h, 0, 0x0E121B, 215);
    if (drawing) {
        gfx_rect(0, h - 1, w, 1, 0x2A2F3A);
        int e = logo(R(14), h / 2, R(30));
        e = text(ui_bold, 15, e + R(10), 0, h, "Tough Launcher", 0xFFFFFF);
        if (root[0] && w > R(700)) text(ui_font, 12, e + R(14), 0, h, fit(ui_font, 12, shown(root), w - e - R(450)), 0x6E7787);
    }
    const char *l = W_(T_REFRESH);
    int wdt = tw(ui_font, 13, l) + R(24);
    char update[96];                                 /* while it goes on: how far; then what came of it */
    scpy(update, sizeof update, batch.active ? M("ADB update ", "ADB güncelleme ") : batch.review ?
         M("ADB results", "ADB sonuçları") : M("Update ADB games", "ADB oyunlarını güncelle"));
    if (batch.active) { scat(update, sizeof update, str_int(batch_total())); scat(update, sizeof update, "%"); }
    int uw = bw(update, 0);
    const char *versions = M("Versions","Sürümler");
    int vw = bw(versions,0);
    if (button(w-wdt-uw-vw-R(30), (h-R(28))/2, vw, R(28), versions, B_PLAIN,
               nproj && !mobile.game, 0)) versions_start();
    if (button(w - wdt - uw - R(22), (h - R(28))/2, uw, R(28), update, B_PRIMARY,
               batch.active || batch.review || (nproj > nexamples && !mobile.game), 0)) {
        if (batch.active || batch.review) batch.open = 1;
        else batch_start();
    }
    if (button(w - wdt - R(14), (h - R(28)) / 2, wdt, R(28), l, B_PLAIN, 1, 0)) scan();
}

static void status_bar(int y, int w, int h) {
    pane(0, y, w, h, 0, 0x0C0F17, 225);
    if (!drawing) return;
    gfx_rect(0, y, w, 1, 0x2A2F3A);
    char s[512] = "";
    u32 c = 0x8B949E, dc = 0;
    i64 now = plat_now_us();
    if (msg_until > now) { scpy(s, sizeof s, msg); c = 0xE6E8EE; }
    else if (build_p) {
        scpy(s, sizeof s, W_(T_BUILDING)); scat(s, sizeof s, ": "); scat(s, sizeof s, build_of->name);
        scat(s, sizeof s, " · "); seconds(s, sizeof s, now - build_t0);
        dc = 0xE3B341;
    }
    if (!s[0] && run_p) {
        scpy(s, sizeof s, W_(T_RUNNING)); scat(s, sizeof s, ": "); scat(s, sizeof s, run_of->name);
        if (run_dev[0]) { scat(s, sizeof s, " · "); scat(s, sizeof s, run_dev); }
        scat(s, sizeof s, " · pid "); scat(s, sizeof s, str_int(proc_pid(run_p)));
        dc = 0x4CC38A;
    }
    if (msg_until <= now) {                          /* the work in the background, after what is in front */
        char b[256];
        background_text(b, sizeof b);
        if (b[0]) {
            if (s[0]) scat(s, sizeof s, "   ·   "); else dc = 0xE3B341;
            scat(s, sizeof s, b);
        }
    }
    if (!s[0]) scpy(s, sizeof s, W_(T_READY));
    int x = R(14);
    if (dc) { gfx_circle(x + R(4), y + h / 2, R(4), dc); x += R(16); }
    int e = text(ui_font, 12, x, y, h, s, c);
    if (build_p && run_p && msg_until <= now) {
        char r[256] = " · ";
        scat(r, sizeof r, W_(T_RUNNING)); scat(r, sizeof r, ": "); scat(r, sizeof r, run_of->name);
        text(ui_font, 12, e, y, h, r, 0x8B949E);
    }
    const char *k = W_(T_KEYS);
    int kw = tw(ui_font, 11.5f, k);
    if (kw < w / 2 && e + kw + R(30) < w) text(ui_font, 11.5f, w - kw - R(14), y, h, k, 0x5D6575);
}

static void no_engine(int w, int h) {
    const char *t = W_(T_NO_ENGINE), *b = W_(T_PICK_ENGINE);
    int cw = (int)max64(bw(b, 0), tw(ui_bold, 18, t)) + R(96);
    pane((w - cw) / 2, h / 2 - R(166), cw, R(226), R(16), 0x0A0D15, 205);   /* a card over the machine */
    if (drawing) {
        backdrop_draw();
        logo((w - R(56)) / 2, h / 2 - R(112), R(56));
        text(ui_bold, 18, (w - tw(ui_bold, 18, t)) / 2, h / 2 - R(60), R(30), t, 0xFFFFFF);
    }
    int wdt = bw(b, 0);
    if (button((w - wdt) / 2, h / 2, wdt, R(34), b, B_PRIMARY, 1, 0)) {
        char dir[1024];
        if (sys_pick_folder(b, dir, sizeof dir) && is_root(dir)) { scpy(root, sizeof root, dir); scan(); save_config(); }
        input_release_all();
    }
}

static void ui(void) {
    int w = gfx_w, h = gfx_h;
    if (!drawing) npanes = 0;                        /* laid out again in this pass */
    if (mobile_open()) { mobile_ui(); return; }
    if (!root[0]) { no_engine(w, h); return; }
    int top = R(48), stat = R(28), side = (int)min64(R(250), w * 36 / 100);
    if (drawing) backdrop_draw();
    main_panel(side, top, w - side, h - top - stat);
    sidebar(0, top, side, h - top - stat);
    if (drawing) gfx_rect(side - 1, top, 1, h - top - stat, 0x2A2F3A);
    top_bar(w, top);
    status_bar(h - stat, w, stat);
}

/* ---------------------------------------------------------------- the program */

/* what both windows share: the words, the fonts, the screen's scale, the backdrop, the launcher's folder */
static void ui_init(void) {
    words = seq(plat_language(), "tr") ? words_tr : words_en;
    tough_gpu_key = 0;
    tough_vsync = 1;
    tough_set_fps_limit(60);
#if defined(_WIN32)
    ui_font = font_open("C:/Windows/Fonts/SegUIVar.ttf");    /* Segoe UI, variable: its bold at any weight */
    ui_bold = ui_font ? font_style(ui_font, 640, 0, 0) : 0;
    if (!ui_font) { ui_font = font_open("C:/Windows/Fonts/segoeui.ttf"); ui_bold = font_open("C:/Windows/Fonts/segoeuib.ttf"); }
    if (!ui_bold) ui_bold = ui_font;
    mono = font_open("C:/Windows/Fonts/CascadiaMono.ttf");
    if (!mono) mono = font_open("C:/Windows/Fonts/consola.ttf");
    target_x64 = 1;                                      /* until the settings say otherwise */
#else
    ui_font = font_open("/System/Library/Fonts/SFNS.ttf");
    if (!ui_font) ui_font = font_open("/System/Library/Fonts/Supplemental/Arial.ttf");
    ui_bold = ui_font ? font_style(ui_font, 640, 0, 0) : 0;
    if (!ui_bold) ui_bold = ui_font;
    mono = font_open("/System/Library/Fonts/SFNSMono.ttf");
    if (!mono) mono = font_open("/System/Library/Fonts/Menlo.ttc");
#endif
    if (!mono) mono = ui_font;
    u = sys_ui_scale();
    backdrop_init();
    scpy(cfg_dir, sizeof cfg_dir, sys_config_dir());
    join(pick_path, sizeof pick_path, cfg_dir, "device.txt");
}

static void init(void) {
    ui_init();
    tough_esc_quits = 0;                             /* Esc stops the game, not the launcher */
    join(cfg_path, sizeof cfg_path, cfg_dir, "launcher.txt");
    char engine[1024] = "";
    load_config(engine, sizeof engine);
    char d[1024];                                    /* the engine this program was built from: above it */
    scpy(d, sizeof d, sys_exe_path());
    for (int i = 0; i < 10 && d[0] && !seq(d, "/"); i++) {
        parent_of(d, sizeof d, d);
        if (is_root(d)) { scpy(root, sizeof root, d); break; }
    }
    if (!root[0] && engine[0] && is_root(engine)) scpy(root, sizeof root, engine);
    sel = -1;
    scan();
    if (nproj > nexamples && sel < nexamples) sel = nexamples;   /* opening on a game, not an example: */
    for (int i = nexamples; i < nproj; i++)          /* the one played last */
        if (proj[i]->played > (sel >= 0 ? proj[sel]->played : 0)) sel = i;
    save_config();
}

static i64 tick;

static void update(void) {
    tick++;
    backdrop_update();
    if (tick % 60 == 1) {                            /* now and then: the screen's scale, what is built */
        f32 s = sys_ui_scale() / (f32)max64(tough_pixel_scale, 1);
        if (s > 0) u = s;
        for (int i = 0; i < nproj; i++) {
            char exe[1200];
            Project *q = proj[i];
            exe_of(q, exe, sizeof exe);
            q->built = sys_exists(exe);
            q->fresh = q->built && (build_of == q || !stale(q, exe));
            if (!q->example) { pic_check(q); icon_check(q); }
        }
    }
    if (build_p) pump(&build_p, build_of, 1);
    if (run_p) pump(&run_p, run_of, 0);
    pick_check();
    int dialog = mobile_open();
    jobs_tick();
    mobile_tick();
    batch_tick();
    if (dialog && !mobile_open()) return;
    mx = mouse_x();
    my = mouse_y();
    clicked = mouse_hit();
    wheel = mouse_wheel();
    drawing = 0;
    ui();
    if (dialog || mobile_open()) return;
    if (!root[0] || sel < 0 || sel >= nproj) return;
    Project *p = proj[sel];
    if (key_hit(KEY_UP) && sel > 0) { sel--; save_config(); }
    if (key_hit(KEY_DOWN) && sel < nproj - 1) { sel++; save_config(); }
    p = proj[sel];
    if (key_hit(KEY_ENTER)) start_run(p);               /* play: built first if it must be */
    if (key_hit(KEY_B)) start_build(p, 0);
    if (key_hit(KEY_D) && !build_p) open_picker(p);    /* as a device: the list */
    if (key_hit(KEY_R)) start_run(p);
    if (key_hit(KEY_L)) p->show_log = !p->show_log;
    if (key_hit(KEY_ESC)) stop(0);
}

static void draw(void) {
    mx = mouse_x();
    my = mouse_y();
    drawing = 1;
    ui();
    mobile_toast();
}

/* ---------------------------------------------------------------- the device list (--pick-device)
 * The launcher run again, as a window of its own: the phones, then the tablets, the most played on first and
 * iPhone and Android mixed (the engine's tough_devices), each drawn to its shape with its cutout, held upright or
 * sideways. A click (or Enter) writes the answer in device.txt and closes it; Esc or Cancel closes it. */

static int pk_held, pk_sel, pk_first, pk_hover = -1;  /* sideways; the one chosen with the keys; the first line shown */
static int pk_order[64], pk_n, pk_phones;            /* tough_devices in the order shown: the phones, then the tablets */
static int pk_cols = 1, pk_lines, pk_shown;          /* from the last layout: the columns, the lines, how many fit */
static char pk_game[128], pk_last[64];

/* a device as a little picture: its body, its screen, its cutout (or the SE's button), the long side `box` long,
 * its middle at (cx, cy); sideways, the cutout is on the left */
static void device_shape(const Device *d, int held, int cx, int cy, int box) {
    int button = d->os == DEV_IOS && !d->corner;     /* the iPhone SE: a forehead, a chin and its round button */
    int bz = (int)max64(R(2), box / (d->tablet ? 15 : 24)), chin = button ? box / 8 : 0;
    int sl = box - 2 * bz - 2 * chin, ss = (int)max64((i64)sl * d->w / d->h, 4);   /* the screen: long, short side */
    int rad = (int)((i64)d->corner * sl / d->h), bw = ss + 2 * bz, bh = sl + 2 * bz + 2 * chin;
    if (held) { int t = bw; bw = bh; bh = t; }
    int bx = cx - bw / 2, by = cy - bh / 2;
    rrect(bx, by, bw, bh, rad + bz + (button ? R(2) : 0), 0x3A4252);                  /* the body */
    int sx = held ? bx + bz + chin : bx + bz, sy = held ? by + bz : by + bz + chin;
    int sw = held ? sl : ss, sh = held ? ss : sl;
    rrect(sx, sy, sw, sh, rad, 0x162746);                                              /* the screen */
    gfx_rect(sx + rad / 2, sy + sh / 3, sw - rad, 1, 0x1C3156);                       /* a glint across it */
    if (button) {
        int r = (int)max64(chin * 3 / 10, 1);
        if (held) gfx_circle(bx + bw - chin / 2 - bz / 2, cy, r, 0x262C38);
        else gfx_circle(cx, by + bh - chin / 2 - bz / 2, r, 0x262C38);
    }
    /* the cutout, along the top edge held upright (the left edge sideways): a = across it, b = into the screen */
    int across = ss, along = (int)max64(sl, 1);
    int a = 0, b = 0, la = 0, lb = 0, round_r = 0;
    if (d->cut == CUT_ISLAND) { la = across * 32 / 100; lb = (int)max64(along * 43 / 1000, 2); b = (int)max64(along * 14 / 1000, 1); round_r = lb / 2; }
    else if (d->cut == CUT_NOTCH) { la = across / 2; lb = (int)max64(along * 4 / 100, 2); round_r = lb / 2; }
    if (la) {
        a = (across - la) / 2;
        if (held) rrect(sx + b, sy + a, lb, la, round_r, 0x05070C);
        else rrect(sx + a, sy + b, la, lb, round_r, 0x05070C);
        if (d->cut == CUT_NOTCH) {                   /* square where it meets the edge */
            if (held) gfx_rect(sx, sy + a, lb / 2, la, 0x05070C);
            else gfx_rect(sx + a, sy, la, lb / 2, 0x05070C);
        }
    }
    if (d->cut == CUT_HOLE || d->cut == CUT_DROP) {
        int r = (int)max64(across * (d->cut == CUT_DROP ? 5 : 3) / 100, 1), off = d->cut == CUT_DROP ? 0 : r + (int)max64(along * 2 / 100, 1);
        if (held) gfx_circle(sx + off, sy + sh / 2, r, 0x05070C);
        else gfx_circle(sx + sw / 2, sy + off, r, 0x05070C);
    }
}

static void pick_done(int i) {
    char t[160] = "pick ";
    scat(t, sizeof t, tough_devices[i].id);
    scat(t, sizeof t, pk_held ? " l\n" : " p\n");
    plat_write_file(pick_path, t, str_len(t));
    tough_quit();
}

static void pick_init(void) {
    ui_init();
    usize size = 0;                                  /* what it is for: device.txt, written by the launcher */
    char *t = plat_read_file(pick_path, &size);
    for (char *l = t; l && *l;) {
        char *e = l;
        while (*e && *e != '\n') e++;
        char c = *e;
        *e = 0;
        if (starts(l, "game ")) scpy(pk_game, sizeof pk_game, l + 5);
        else if (starts(l, "held ")) pk_held = l[5] == 'l';
        else if (starts(l, "last ")) scpy(pk_last, sizeof pk_last, l + 5);
        *e = c;
        l = c ? e + 1 : e;
    }
    if (t) plat_free(t, size + 1);
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < tough_device_count && pk_n < 64; i++)
            if (tough_devices[i].tablet == k) pk_order[pk_n++] = i;
    for (int i = 0; i < pk_n; i++) if (!tough_devices[pk_order[i]].tablet) pk_phones = i + 1;
    for (int i = 0; i < pk_n; i++) if (seq(tough_devices[pk_order[i]].id, pk_last)) pk_sel = i;
}

/* the lines of the list: a section's title, or a row of cards (its first device in pk_order) */
static int pk_line(int k, int *first, int *count) {   /* 1: a title, 0: a row */
    int rows0 = (pk_phones + pk_cols - 1) / pk_cols;
    if (k == 0) return 1;
    if (k <= rows0) { *first = (k - 1) * pk_cols; *count = (int)min64(pk_cols, pk_phones - *first); return 0; }
    if (k == rows0 + 1) return 1;
    *first = pk_phones + (k - rows0 - 2) * pk_cols;
    *count = (int)min64(pk_cols, pk_n - *first);
    return 0;
}
static int pk_line_of(int i) {                       /* the line a device is on */
    int rows0 = (pk_phones + pk_cols - 1) / pk_cols;
    return i < pk_phones ? 1 + i / pk_cols : rows0 + 2 + (i - pk_phones) / pk_cols;
}

static void device_card(const Device *d, int x, int y, int cw, int ch, int hover, int chosen) {
    rrect(x, y, cw, ch, R(8), chosen ? 0x2D3546 : hover ? 0x232832 : 0x131720);
    if (chosen) {                                    /* a ring: the one Enter runs */
        rrect(x - R(1), y - R(1), cw + R(2), R(2), R(1), 0x3A7BEA);
        rrect(x - R(1), y + ch - R(1), cw + R(2), R(2), R(1), 0x3A7BEA);
        gfx_rect(x - R(1), y, R(2), ch, 0x3A7BEA);
        gfx_rect(x + cw - R(1), y, R(2), ch, 0x3A7BEA);
    }
    int aw = cw - R(24), ah = R(66);                /* its picture as large as fits that room, held as chosen */
    int box = (int)min64(pk_held ? aw : ah, (i64)(pk_held ? ah : aw) * d->h / d->w);
    device_shape(d, pk_held, x + cw / 2, y + R(10) + ah / 2, box);
    int ty = y + R(10) + ah + R(8), m = cw - R(12);
    const char *nm = fit(chosen ? ui_bold : ui_font, 12.5f, d->name, m);
    text(chosen ? ui_bold : ui_font, 12.5f, x + (cw - tw(chosen ? ui_bold : ui_font, 12.5f, nm)) / 2, ty, R(18), nm, chosen ? 0xFFFFFF : 0xC9D1D9);
    char s[64] = "";                                 /* its pixels, as held */
    scat(s, sizeof s, str_int(pk_held ? d->h : d->w));
    scat(s, sizeof s, " × ");
    scat(s, sizeof s, str_int(pk_held ? d->w : d->h));
    text(ui_font, 11.5f, x + (cw - tw(ui_font, 11.5f, s)) / 2, ty + R(18), R(16), s, 0x7D8697);
    const char *os = d->os == DEV_IOS ? "iOS" : "Android";
    char hz[32] = "  ·  ";
    scat(hz, sizeof hz, str_int(d->hz));
    scat(hz, sizeof hz, " Hz");
    int w1 = tw(ui_font, 11.5f, os), w2 = tw(ui_font, 11.5f, hz), ox = x + (cw - w1 - w2) / 2;
    ox = text(ui_font, 11.5f, ox, ty + R(34), R(16), os, d->os == DEV_IOS ? 0x79C0FF : 0x4CC38A);
    text(ui_font, 11.5f, ox, ty + R(34), R(16), hz, 0x6E7787);
}

static void pick_ui(void) {
    int w = gfx_w, h = gfx_h;
    if (!drawing) npanes = 0;
    int top = R(56), stat = R(28), pad = R(22);
    if (drawing) backdrop_draw();
    pane(0, 0, w, top, 0, 0x0E121B, 215);
    pane(0, top, w, h - top - stat, 0, 0x080B12, 110);
    pane(0, h - stat, w, stat, 0, 0x0C0F17, 225);
    const char *cl = W_(T_CANCEL);                   /* the top: what this is, for which game; Cancel */
    int cbw = bw(cl, 0);
    if (button(w - cbw - R(14), (top - R(28)) / 2, cbw, R(28), cl, B_PLAIN, 1, 0)) tough_quit();
    if (drawing) {
        gfx_rect(0, top - 1, w, 1, 0x2A2F3A);
        gfx_rect(0, h - stat, w, 1, 0x2A2F3A);
        int e = logo(R(14), top / 2, R(30)) + R(10), room = w - cbw - R(28) - e;
        text(ui_bold, 15, e, R(9), R(22), fit(ui_bold, 15, W_(T_DEVICE), room), 0xFFFFFF);
        char sub[256] = "";
        if (pk_game[0]) { scpy(sub, sizeof sub, pk_game); scat(sub, sizeof sub, ": "); }
        scat(sub, sizeof sub, W_(T_PICK_SUB));
        text(ui_font, 12, e, R(30), R(18), fit(ui_font, 12, sub, room), 0x7D8697);
        const char *k = W_(T_PICK_KEYS);
        text(ui_font, 11.5f, R(14), h - stat, stat, fit(ui_font, 11.5f, k, w - R(28)), 0x5D6575);
    }
    int y = top + R(14), oh = R(28), ox = pad, end;    /* held: upright or sideways */
    if (drawing) ox = text(ui_font, 12.5f, ox, y, oh, W_(T_HELD), 0x7D8697) + R(8);
    else ox += tw(ui_font, 12.5f, W_(T_HELD)) + R(8);
    const char *hl[2] = {W_(T_PORTRAIT), W_(T_LANDSCAPE)};
    int c = choice(ox, y, oh, hl, 2, pk_held, &end);
    if (c >= 0) pk_held = c;
    int cw = R(136), ch = R(144), gap = R(10), head = R(30);   /* the cards, a line at a time, as many as fit */
    int gx = pad, gy = y + oh + R(14), gw = w - 2 * pad, bottom = h - stat - R(8);
    pk_cols = (int)max64((gw + gap) / (cw + gap), 1);
    cw = (gw - gap * (pk_cols - 1)) / pk_cols;       /* the row's whole width */
    if (cw > R(170)) cw = R(170);
    int rows0 = (pk_phones + pk_cols - 1) / pk_cols;
    pk_lines = 2 + rows0 + (pk_n - pk_phones + pk_cols - 1) / pk_cols;
    if (!drawing && wheel) pk_first -= wheel;
    pk_first = (int)clamp64(pk_first, 0, pk_lines - 1);
    pk_hover = -1;
    pk_shown = 0;
    for (int k = pk_first, cy = gy; k < pk_lines; k++) {
        int first = 0, count = 0, title = pk_line(k, &first, &count), lh = title ? head : ch + gap;
        if (cy + (title ? head : ch) > bottom) break;  /* only whole lines: nothing drawn past the list's edge */
        pk_shown++;
        if (title) {
            if (drawing) text(ui_bold, 11, gx + R(2), cy + R(6), head - R(6), W_(k == 0 ? T_PHONES : T_TABLETS), 0x7D8697);
        } else
            for (int j = 0; j < count; j++) {
                int i = first + j, x = gx + j * (cw + gap), hover = in(x, cy, cw, ch);
                if (hover) pk_hover = i;
                if (!drawing && clicked && hover) { pick_done(pk_order[i]); return; }
                if (drawing) device_card(&tough_devices[pk_order[i]], x, cy, cw, ch, hover, i == pk_sel);
            }
        cy += lh;
    }
    if (drawing && (pk_first > 0 || pk_first + pk_shown < pk_lines)) {   /* more above or below: a thin bar */
        int th = bottom - gy, bh = (int)max64(th * pk_shown / pk_lines, R(20)), by = gy + (th - bh) * pk_first / (int)max64(pk_lines - pk_shown, 1);
        rrect(w - R(9), by, R(4), bh, R(2), 0x2F3441);
    }
}

static i64 pk_tick;
static void pick_update(void) {
    pk_tick++;
    backdrop_update();
    if (pk_tick % 60 == 1) {
        f32 s = sys_ui_scale() / (f32)max64(tough_pixel_scale, 1);
        if (s > 0) u = s;
    }
    mx = mouse_x();
    my = mouse_y();
    clicked = mouse_hit();
    wheel = mouse_wheel();
    drawing = 0;
    pick_ui();
    int was = pk_sel;
    if (key_hit(KEY_LEFT)) pk_sel--;
    if (key_hit(KEY_RIGHT)) pk_sel++;
    if (key_hit(KEY_UP)) pk_sel -= pk_cols;
    if (key_hit(KEY_DOWN)) pk_sel += pk_cols;
    pk_sel = (int)clamp64(pk_sel, 0, pk_n - 1);
    if (key_hit(KEY_TAB)) pk_held = !pk_held;
    if (key_hit(KEY_ENTER)) pick_done(pk_order[pk_sel]);
    if (pk_sel != was || pk_tick == 1) {             /* the chosen one kept in view, its section's title too */
        int line = pk_line_of(pk_sel), first_row = pk_sel < pk_phones ? pk_sel < pk_cols : pk_sel - pk_phones < pk_cols;
        if (line - first_row < pk_first) pk_first = line - first_row;
        if (line >= pk_first + pk_shown) pk_first = line - pk_shown + 1;
    }
}

static void pick_draw(void) {
    mx = mouse_x();
    my = mouse_y();
    drawing = 1;
    pick_ui();
}

int tough_main(void) {
    tough_intro = 0;                                 /* a tool: it opens at once */
    if (plat_has_arg("--pick-device")) return tough_run("Tough Launcher", 880, 600, pick_init, pick_update, pick_draw);
    int r = tough_run("Tough Launcher", 600, 390, init, update, draw);
    if (mobile.proc) proc_stop(mobile.proc);
    batch_stop();
    jobs_stop_all();
    if (run_p) proc_stop(run_p);                     /* nothing of ours left behind */
    if (build_p) proc_stop(build_p);
    if (pick_p) proc_stop(pick_p);
    return r;
}
