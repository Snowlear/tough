/* Tough Launcher on Windows: kernel32 and user32 as the engine's platform layer uses them, declared here; the
 * folder picker from shell32 and ole32, looked up when first wanted. Paths are UTF-8 with '/' on our side and
 * UTF-16 with '\' on the system's. No SDK headers. */
#include "sys.h"

#define WINAPI __stdcall
#define IMPORT __declspec(dllimport)
typedef void *WH;                                    /* a HANDLE */
typedef u16 WC;                                      /* a UTF-16 unit */

typedef struct { u32 len; void *desc; i32 inherit; } SecAttr;
typedef struct {
    u32 cb; WC *reserved, *desktop, *title; u32 x, y, xsize, ysize, xchars, ychars, fill, flags;
    u16 show, cbreserved2; u8 *reserved2; WH in, out, err;
} StartInfo;
typedef struct { WH process, thread; u32 pid, tid; } ProcInfo;
typedef struct { u32 attrs, created[2], accessed[2], written[2], size_hi, size_lo, res0, res1; WC name[260], alt[14]; } FindData;
typedef struct { u16 year, month, weekday, day, hour, minute, second, ms; } SysTime;
typedef struct { WH owner; void *root; WC *display, *title; u32 flags; void *fn; i64 param; i32 image; } BrowseInfo;

IMPORT i32  WINAPI CreatePipe(WH *rd, WH *wr, SecAttr *sa, u32 size);
IMPORT i32  WINAPI SetHandleInformation(WH h, u32 mask, u32 flags);
IMPORT i32  WINAPI CreateProcessW(const WC *app, WC *cmd, SecAttr *pa, SecAttr *ta, i32 inherit, u32 flags, void *env,
                                  const WC *cwd, StartInfo *si, ProcInfo *pi);
IMPORT i32  WINAPI CloseHandle(WH h);
IMPORT i32  WINAPI PeekNamedPipe(WH h, void *buf, u32 size, u32 *read, u32 *avail, u32 *left);
IMPORT i32  WINAPI ReadFile(WH h, void *buf, u32 n, u32 *read, void *ov);
IMPORT u32  WINAPI WaitForSingleObject(WH h, u32 ms);
IMPORT i32  WINAPI GetExitCodeProcess(WH h, u32 *code);
IMPORT WH   WINAPI CreateJobObjectW(SecAttr *sa, const WC *name);
IMPORT i32  WINAPI AssignProcessToJobObject(WH job, WH process);
IMPORT i32  WINAPI TerminateJobObject(WH job, u32 code);
IMPORT u32  WINAPI ResumeThread(WH thread);
IMPORT WH   WINAPI CreateFileW(const WC *path, u32 access, u32 share, SecAttr *sa, u32 disp, u32 flags, WH tmpl);
IMPORT u32  WINAPI GetFileAttributesW(const WC *path);
IMPORT i32  WINAPI GetFileAttributesExW(const WC *path, i32 level, void *info);
IMPORT WH   WINAPI FindFirstFileW(const WC *pattern, FindData *fd);
IMPORT i32  WINAPI FindNextFileW(WH h, FindData *fd);
IMPORT i32  WINAPI FindClose(WH h);
IMPORT i32  WINAPI CreateDirectoryW(const WC *path, void *sa);
IMPORT u32  WINAPI GetEnvironmentVariableW(const WC *name, WC *buf, u32 size);
IMPORT u32  WINAPI GetModuleFileNameW(WH module, WC *buf, u32 size);
IMPORT void WINAPI GetLocalTime(SysTime *t);
IMPORT void WINAPI GetSystemTimeAsFileTime(u32 *ft);
IMPORT i32  WINAPI MultiByteToWideChar(u32 cp, u32 flags, const char *s, i32 n, WC *w, i32 wn);
IMPORT i32  WINAPI WideCharToMultiByte(u32 cp, u32 flags, const WC *w, i32 wn, char *s, i32 n, const char *def, i32 *used);
IMPORT WH   WINAPI GlobalAlloc(u32 flags, usize bytes);
IMPORT void *WINAPI GlobalLock(WH h);
IMPORT i32  WINAPI GlobalUnlock(WH h);
IMPORT WH   WINAPI GlobalFree(WH h);
IMPORT WH   WINAPI LoadLibraryA(const char *name);
IMPORT void *WINAPI GetProcAddress(WH module, const char *name);
IMPORT i32  WINAPI OpenClipboard(WH owner);
IMPORT i32  WINAPI EmptyClipboard(void);
IMPORT WH   WINAPI SetClipboardData(u32 format, WH data);
IMPORT i32  WINAPI CloseClipboard(void);

enum { CP_UTF8_ = 65001, HANDLE_FLAG_INHERIT_ = 1, STARTF_USESTDHANDLES_ = 0x100, CREATE_SUSPENDED_ = 4,
       CREATE_NEW_CONSOLE_ = 0x10, BELOW_NORMAL_PRIORITY_ = 0x4000, CREATE_NO_WINDOW_ = 0x08000000, DETACHED_PROCESS_ = 8, GENERIC_RW_ = 0xC0000000u,
       OPEN_EXISTING_ = 3, FILE_ATTRIBUTE_DIRECTORY_ = 0x10, INVALID_ATTRS_ = 0xFFFFFFFFu, WAIT_OBJECT_0_ = 0,
       CF_UNICODETEXT_ = 13, GMEM_MOVEABLE_ = 2, BIF_RETURNONLYFSDIRS_ = 1, BIF_NEWDIALOGSTYLE_ = 0x40 };
#define INVALID_WH ((WH)(i64)-1)

/* ---------------------------------------------------------------- text and paths */

/* UTF-8 to UTF-16, '/' turned to '\' if `path`; 0 if it does not fit */
static WC *wide(const char *s, WC *w, int cap, int path) {
    int n = MultiByteToWideChar(CP_UTF8_, 0, s, -1, w, cap);
    if (n <= 0) return 0;
    if (path) for (int i = 0; w[i]; i++) if (w[i] == '/') w[i] = '\\';
    return w;
}

/* UTF-16 to UTF-8, '\' turned to '/' */
static char *narrow(const WC *w, char *s, int cap) {
    int n = WideCharToMultiByte(CP_UTF8_, 0, w, -1, s, cap, 0, 0);
    if (n <= 0) { s[0] = 0; return s; }
    for (int i = 0; s[i]; i++) if (s[i] == '\\') s[i] = '/';
    return s;
}

static const char *env_path(const WC *name, char *out, int cap) {
    WC w[1024];
    u32 n = GetEnvironmentVariableW(name, w, 1024);
    if (!n || n >= 1024) { out[0] = 0; return out; }
    return narrow(w, out, cap);
}

IMPORT i32 WINAPI MessageBoxW(WH owner, const WC *text, const WC *title, u32 flags);
IMPORT WH WINAPI GetActiveWindow(void);

static void sys_android_warning(const char *message) {
    static WC text[4096];
    if (wide(message, text, 4096, 0))
        MessageBoxW(GetActiveWindow(), text, L"Tough Launcher - Android", 0x30);
}

/* a command line from argv, each argument quoted the way programs read them back */
static int command_line(const char *const *argv, WC *cmd, int cap) {
    static char line[8192];
    usize k = 0;
    for (int i = 0; argv[i]; i++) {
        const char *a = argv[i];
        int quote = !a[0];
        for (const char *c = a; *c; c++) quote |= *c == ' ' || *c == '\t' || *c == '"';
        if (i && k < sizeof line - 1) line[k++] = ' ';
        if (quote && k < sizeof line - 1) line[k++] = '"';
        int bs = 0;                                          /* backslashes waiting: doubled only before a quote */
        for (const char *c = a; *c && k < sizeof line - 2 * (usize)bs - 8; c++) {
            char ch = i == 0 && *c == '/' ? '\\' : *c;       /* the program's own path the system's way */
            if (ch == '\\') { bs++; continue; }
            for (int j = 0; j < (ch == '"' ? 2 * bs + 1 : bs); j++) line[k++] = '\\';
            bs = 0;
            line[k++] = ch;
        }
        for (int j = 0; j < (quote ? 2 * bs : bs) && k < sizeof line - 2; j++) line[k++] = '\\';
        if (quote && k < sizeof line - 1) line[k++] = '"';
    }
    line[k] = 0;
    return wide(line, cmd, cap, 0) != 0;
}

/* ---------------------------------------------------------------- processes */

struct Proc { WH process, job, out; u32 pid; int done, code; };

/* argv started in cwd; its output on a pipe (*out) or nowhere; in a job of its own, so that ending the job ends
 * what it started too; flags: CREATE_NO_WINDOW for a console program whose output we read */
static int start(const char *const *argv, const char *cwd, WH *out, u32 flags, ProcInfo *pi, WH *job) {
    static WC cmd[8192];
    WC wcwd[1024];
    if (!command_line(argv, cmd, 8192)) return 0;
    SecAttr sa = {sizeof sa, 0, 1};
    WH rd = 0, wr = 0, nul = CreateFileW(L"NUL", GENERIC_RW_, 3, &sa, OPEN_EXISTING_, 0, 0);
    if (out) {
        if (!CreatePipe(&rd, &wr, &sa, 0)) { if (nul != INVALID_WH) CloseHandle(nul); return 0; }
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT_, 0);   /* our end stays ours */
    }
    StartInfo si;
    mem_set(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.flags = STARTF_USESTDHANDLES_;
    si.in = nul;
    si.out = si.err = out ? wr : nul;
    mem_set(pi, 0, sizeof *pi);
    int ok = CreateProcessW(0, cmd, 0, 0, 1, flags | CREATE_SUSPENDED_, 0,
                            cwd && cwd[0] ? wide(cwd, wcwd, 1024, 1) : 0, &si, pi);
    if (nul != INVALID_WH) CloseHandle(nul);
    if (out) CloseHandle(wr);                                /* the child holds the other end now */
    if (!ok) { if (out) CloseHandle(rd); return 0; }
    *job = CreateJobObjectW(0, 0);
    if (*job) AssignProcessToJobObject(*job, pi->process);
    ResumeThread(pi->thread);
    CloseHandle(pi->thread);
    if (out) *out = rd;
    return 1;
}

static Proc *proc_begin(const char *const *argv, const char *cwd, u32 flags) {
    ProcInfo pi;
    WH out = 0, job = 0;
    if (!start(argv, cwd, &out, CREATE_NO_WINDOW_ | flags, &pi, &job)) return 0;
    Proc *p = plat_alloc(sizeof *p);
    p->process = pi.process;
    p->job = job;
    p->out = out;
    p->pid = pi.pid;
    return p;
}

Proc *proc_start(const char *const *argv, const char *cwd) { return proc_begin(argv, cwd, 0); }
Proc *proc_start_low(const char *const *argv, const char *cwd) { return proc_begin(argv, cwd, BELOW_NORMAL_PRIORITY_); }   /* what it starts, too */

int proc_pid(const Proc *p) { return p ? (int)p->pid : 0; }

int proc_read(Proc *p, char *buf, int cap) {
    if (!p || !p->out || cap <= 0) return 0;
    u32 avail = 0, got = 0;
    if (!PeekNamedPipe(p->out, 0, 0, 0, &avail, 0)) { CloseHandle(p->out); p->out = 0; return 0; }   /* every writer gone */
    if (!avail) return 0;
    if (!ReadFile(p->out, buf, avail < (u32)cap ? avail : (u32)cap, &got, 0)) return 0;
    return (int)got;
}

static void ended(Proc *p) {
    u32 code = 0;
    GetExitCodeProcess(p->process, &code);
    p->done = 1;
    p->code = (int)code;                                     /* a crash's status reads as a negative number */
}

int proc_done(Proc *p, int *code) {
    if (!p) return 1;
    if (!p->done && WaitForSingleObject(p->process, 0) == WAIT_OBJECT_0_) ended(p);
    if (p->done && code) *code = p->code;
    return p->done;
}

void proc_stop(Proc *p) {
    if (!p || p->done) return;
    if (p->job) TerminateJobObject(p->job, 1);              /* the whole job: a build's compiler too */
    if (WaitForSingleObject(p->process, 3000) == WAIT_OBJECT_0_) ended(p);
    else p->done = 1;
}

void proc_free(Proc *p) {
    if (!p) return;
    if (p->out) CloseHandle(p->out);
    if (p->job) CloseHandle(p->job);
    if (p->process) CloseHandle(p->process);
    plat_free(p, sizeof *p);
}

/* something handed over and not watched */
static void detach(const char *const *argv, u32 flags) {
    ProcInfo pi;
    WH job = 0;
    if (!start(argv, 0, 0, flags, &pi, &job)) return;
    CloseHandle(pi.process);
    if (job) CloseHandle(job);                              /* the job goes; what is in it lives on */
}

/* ---------------------------------------------------------------- files and folders */

int sys_exists(const char *path) {
    WC w[1024];
    return path && path[0] && wide(path, w, 1024, 1) && GetFileAttributesW(w) != INVALID_ATTRS_;
}

i64 sys_mtime(const char *path) {
    WC w[1024];
    u32 a[9];                                         /* attributes, created, accessed, written, size */
    if (!path || !path[0] || !wide(path, w, 1024, 1) || !GetFileAttributesExW(w, 0, a)) return 0;
    u64 ft = (u64)a[6] << 32 | a[5];                  /* 100 ns since 1601 */
    return (i64)(ft / 10000000u);
}

int sys_list(const char *dir, void (*fn)(void *ctx, const char *name, int is_dir), void *ctx) {
    char pat[1100];
    usize n = str_len(dir);
    if (n + 3 > sizeof pat) return 0;
    mem_copy(pat, dir, n);
    if (n && pat[n - 1] != '/') pat[n++] = '/';
    pat[n++] = '*';
    pat[n] = 0;
    WC w[1100];
    FindData fd;
    if (!wide(pat, w, 1100, 1)) return 0;
    WH h = FindFirstFileW(w, &fd);
    if (h == INVALID_WH) return 0;
    do {
        char name[800];
        narrow(fd.name, name, sizeof name);
        if (name[0] == '.' || !name[0]) continue;
        fn(ctx, name, (fd.attrs & FILE_ATTRIBUTE_DIRECTORY_) != 0);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 1;
}

int sys_mkdirs(const char *path) {
    char p[1024];
    usize n = str_len(path);
    if (n >= sizeof p) return 0;
    mem_copy(p, path, n + 1);
    for (usize i = 3; i <= n; i++)                           /* past "C:/" */
        if (p[i] == '/' || p[i] == '\\' || p[i] == 0) {
            char c = p[i];
            p[i] = 0;
            WC w[1024];
            if (!sys_exists(p) && wide(p, w, 1024, 1)) CreateDirectoryW(w, 0);
            p[i] = c;
        }
    return sys_exists(path);
}

const char *sys_home(void) {
    static char home[1024];
    if (!home[0]) env_path(L"USERPROFILE", home, sizeof home);
    return home[0] ? home : "C:/";
}

const char *sys_exe_path(void) {
    static char path[1024];
    WC w[1024];
    u32 n = GetModuleFileNameW(0, w, 1024);
    if (!n || n >= 1024) { path[0] = 0; return path; }
    return narrow(w, path, sizeof path);
}

const char *sys_config_dir(void) {
    static char dir[1100];
    if (!dir[0]) {
        char base[1024];
        env_path(L"APPDATA", base, sizeof base);
        usize n = str_len(base);
        const char *tail = "/Tough Launcher";
        if (n && n + str_len(tail) < sizeof dir) { mem_copy(dir, base, n); mem_copy(dir + n, tail, str_len(tail) + 1); }
    }
    return dir;
}

f32 sys_ui_scale(void) {
    static u32 (WINAPI *dpi)(void);
    static int looked;
    if (!looked) { looked = 1; WH u = LoadLibraryA("user32.dll"); if (u) dpi = (u32 (WINAPI *)(void))GetProcAddress(u, "GetDpiForSystem"); }
    u32 d = dpi ? dpi() : 96;
    return d >= 96 ? (f32)d / 96.0f : 1;
}

i64 sys_now(void) {
    u32 ft[2];
    GetSystemTimeAsFileTime(ft);
    return (i64)((((u64)ft[1] << 32 | ft[0]) / 10000000u) - 11644473600u);   /* 1601 to 1970 */
}

int sys_time_of_day(void) {
    SysTime t;
    GetLocalTime(&t);
    return t.hour * 3600 + t.minute * 60 + t.second;
}

/* ---------------------------------------------------------------- the desktop */

int sys_pick_folder(const char *message, char *out, int cap) {
    static WH shell, ole;
    if (!shell) { shell = LoadLibraryA("shell32.dll"); ole = LoadLibraryA("ole32.dll"); }
    if (!shell || !ole) return 0;
    void *(WINAPI *browse)(BrowseInfo *) = (void *(WINAPI *)(BrowseInfo *))GetProcAddress(shell, "SHBrowseForFolderW");
    i32 (WINAPI *path_of)(void *, WC *) = (i32 (WINAPI *)(void *, WC *))GetProcAddress(shell, "SHGetPathFromIDListW");
    i32 (WINAPI *co_init)(void *) = (i32 (WINAPI *)(void *))GetProcAddress(ole, "CoInitialize");
    void (WINAPI *co_free)(void *) = (void (WINAPI *)(void *))GetProcAddress(ole, "CoTaskMemFree");
    if (!browse || !path_of || !co_init || !co_free) return 0;
    co_init(0);                                               /* the newer dialog wants COM */
    WC title[512], name[260], path[1024];
    BrowseInfo bi;
    mem_set(&bi, 0, sizeof bi);
    bi.display = name;
    bi.title = wide(message, title, 512, 0);
    bi.flags = BIF_RETURNONLYFSDIRS_ | BIF_NEWDIALOGSTYLE_;
    void *id = browse(&bi);
    if (!id) return 0;
    int ok = path_of(id, path);
    co_free(id);
    if (!ok) return 0;
    char s[1100];
    narrow(path, s, sizeof s);
    usize n = str_len(s);
    if (!n || n + 1 > (usize)cap) return 0;
    mem_copy(out, s, n + 1);
    return 1;
}

static void backslashed(char *d, usize cap, const char *s) {
    usize n = 0;
    for (; *s && n < cap - 1; s++) d[n++] = *s == '/' ? '\\' : *s;
    d[n] = 0;
}

void sys_reveal(const char *path) {
    char sel[1200] = "/select,", p[1100];
    backslashed(p, sizeof p, path);
    usize n = str_len(sel), k = str_len(p);
    if (n + k + 1 > sizeof sel) return;
    mem_copy(sel + n, p, k + 1);
    const char *argv[] = {"explorer.exe", sel, 0};
    detach(argv, 0);
}

void sys_terminal(const char *dir) {
    char wt[1100], d[1100];
    backslashed(d, sizeof d, dir);
    env_path(L"LOCALAPPDATA", wt, sizeof wt);
    usize n = str_len(wt);
    const char *tail = "/Microsoft/WindowsApps/wt.exe";
    if (n && n + str_len(tail) < sizeof wt) mem_copy(wt + n, tail, str_len(tail) + 1);
    if (n && sys_exists(wt)) {                                /* Windows Terminal, there */
        const char *argv[] = {wt, "-d", d, 0};
        detach(argv, 0);
        return;
    }
    const char *argv[] = {"cmd.exe", "/K", "cd", "/d", d, 0};   /* else a console of its own */
    detach(argv, CREATE_NEW_CONSOLE_);
}

void sys_edit(const char *file, int line, int col) {
    char local[1024], at[1200], f[1100];
    env_path(L"LOCALAPPDATA", local, sizeof local);
    backslashed(f, sizeof f, file);
    const char *const tails[] = {"/Programs/Microsoft VS Code/Code.exe", "/Programs/cursor/Cursor.exe"};
    if (line > 0) {
        usize n = str_len(f);
        mem_copy(at, f, n);
        at[n++] = ':';
        const char *l = str_int(line);
        usize k = str_len(l);
        mem_copy(at + n, l, k);
        n += k;
        if (col > 0) { at[n++] = ':'; const char *c = str_int(col); k = str_len(c); mem_copy(at + n, c, k); n += k; }
        at[n] = 0;
        for (usize i = 0; i < sizeof tails / sizeof tails[0]; i++) {   /* an editor that can go to a line */
            char exe[1200];
            usize m = str_len(local), t = str_len(tails[i]);
            if (!m || m + t >= sizeof exe) continue;
            mem_copy(exe, local, m);
            mem_copy(exe + m, tails[i], t + 1);
            if (sys_exists(exe)) {
                const char *argv[] = {exe, "-g", at, 0};
                detach(argv, CREATE_NO_WINDOW_);
                return;
            }
        }
    }
    const char *argv[] = {"notepad.exe", f, 0};               /* else Notepad */
    detach(argv, 0);
}

void sys_copy(const char *utf8) {
    int n = MultiByteToWideChar(CP_UTF8_, 0, utf8, -1, 0, 0);
    if (n <= 0 || !OpenClipboard(0)) return;
    EmptyClipboard();
    WH g = GlobalAlloc(GMEM_MOVEABLE_, (usize)n * 2);
    WC *w = g ? GlobalLock(g) : 0;
    if (w) {
        MultiByteToWideChar(CP_UTF8_, 0, utf8, -1, w, n);
        GlobalUnlock(g);
        if (!SetClipboardData(CF_UNICODETEXT_, g)) GlobalFree(g);   /* taken: the clipboard owns it now */
    }
    CloseClipboard();
}
