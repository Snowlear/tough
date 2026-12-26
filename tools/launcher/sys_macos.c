/* Tough Launcher on macOS: libSystem for the processes and folders, AppKit through the Objective-C runtime
 * (as the engine's platform layer does) for the folder picker and the clipboard. No SDK headers. */
#include "sys.h"
#include "macos.h"

/* ---------------------------------------------------------------- libSystem */
int   pipe(int fds[2]);
int   fcntl(int fd, int cmd, ...);
i64   read(int fd, void *buf, usize n);
int   close(int fd);
int   access(const char *path, int mode);
int   mkdir(const char *path, unsigned short mode);
int   kill(int pid, int sig);
int   waitpid(int pid, int *status, int options);
int   usleep(u32 us);
int   setpriority(int which, u32 who, int priority);
char *getenv(const char *name);
char ***_NSGetEnviron(void);
int   _NSGetExecutablePath(char *buf, u32 *size);
i64   time(i64 *t);
void *localtime_r(const i64 *t, int *tm);
int   posix_spawn(int *pid, const char *path, void *const *actions, void *const *attr, char *const argv[], char *const envp[]);
int   posix_spawn_file_actions_init(void **a);
int   posix_spawn_file_actions_destroy(void **a);
int   posix_spawn_file_actions_adddup2(void **a, int fd, int to);
int   posix_spawn_file_actions_addopen(void **a, int fd, const char *path, int flags, unsigned short mode);
int   posix_spawnattr_init(void **a);
int   posix_spawnattr_destroy(void **a);
int   posix_spawnattr_setflags(void **a, short flags);
int   posix_spawnattr_setpgroup(void **a, int group);
#if defined(__x86_64__)                              /* Intel: the folder calls with 64-bit inode numbers */
void *opendir(const char *path) __asm__("_opendir$INODE64");
void *readdir(void *d) __asm__("_readdir$INODE64");
#else
void *opendir(const char *path);
void *readdir(void *d);
#endif
int   closedir(void *d);
#if defined(__x86_64__)
int   stat_(const char *path, void *st) __asm__("_stat$INODE64");
#else
int   stat_(const char *path, void *st) __asm__("_stat");
#endif

enum { F_SETFL = 4, O_NONBLOCK = 4, WNOHANG = 1, SIGTERM = 15, SIGKILL = 9,
       SPAWN_SETPGROUP = 2, SPAWN_CLOEXEC_DEFAULT = 0x4000 };

/* ---------------------------------------------------------------- processes */

struct Proc { int pid, fd, done, code; };

static int spawn(const char *const *argv, const char *cwd, int keep_output, int *out_fd) {
    /* through sh, which goes to the folder first and then becomes the program (exec) */
    const char *args[64];
    int n = 0;
    args[n++] = "/bin/sh";
    args[n++] = "-c";
    args[n++] = "cd \"$1\" || exit 127; shift; exec \"$@\"";
    args[n++] = "sh";
    args[n++] = cwd && cwd[0] ? cwd : "/";
    for (int i = 0; argv[i] && n < 63; i++) args[n++] = argv[i];
    args[n] = 0;
    int fds[2] = {-1, -1};
    if (keep_output && pipe(fds) != 0) return -1;
    void *fa = 0, *at = 0;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", 0, 0);
    if (keep_output) {
        posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
        posix_spawn_file_actions_adddup2(&fa, fds[1], 2);
    } else {
        posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", 1, 0);
        posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", 1, 0);
    }
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, SPAWN_SETPGROUP | SPAWN_CLOEXEC_DEFAULT);   /* nothing else of ours leaks in */
    posix_spawnattr_setpgroup(&at, 0);
    int pid = -1;
    if (posix_spawn(&pid, "/bin/sh", &fa, &at, (char *const *)args, *_NSGetEnviron()) != 0) pid = -1;
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (keep_output) {
        close(fds[1]);
        if (pid < 0) { close(fds[0]); return -1; }
        fcntl(fds[0], F_SETFL, O_NONBLOCK);
        *out_fd = fds[0];
    }
    return pid;
}

Proc *proc_start(const char *const *argv, const char *cwd) {
    int fd = -1, pid = spawn(argv, cwd, 1, &fd);
    if (pid < 0) return 0;
    Proc *p = plat_alloc(sizeof *p);
    p->pid = pid;
    p->fd = fd;
    return p;
}

Proc *proc_start_low(const char *const *argv, const char *cwd) {
    Proc *p = proc_start(argv, cwd);
    if (p) setpriority(0, (u32)p->pid, 10);          /* PRIO_PROCESS; what it starts inherits it */
    return p;
}

int proc_pid(const Proc *p) { return p ? p->pid : 0; }

int proc_read(Proc *p, char *buf, int cap) {
    if (!p || p->fd < 0 || cap <= 0) return 0;
    i64 n = read(p->fd, buf, (usize)cap);
    if (n > 0) return (int)n;
    if (n == 0) { close(p->fd); p->fd = -1; }        /* every writer gone */
    return 0;
}

static void reaped(Proc *p, int st) {
    p->done = 1;
    p->code = (st & 0x7f) == 0 ? (st >> 8) & 255 : -(st & 0x7f);
}

int proc_done(Proc *p, int *code) {
    if (!p) return 1;
    if (!p->done) {
        int st = 0;
        if (waitpid(p->pid, &st, WNOHANG) == p->pid) reaped(p, st);
    }
    if (p->done && code) *code = p->code;
    return p->done;
}

void proc_stop(Proc *p) {
    if (!p || p->done) return;
    kill(-p->pid, SIGTERM);                          /* the whole group: a build's compiler too */
    for (int i = 0; i < 150; i++) {                  /* 1.5 s to finish, then no more asking */
        int st = 0;
        if (waitpid(p->pid, &st, WNOHANG) == p->pid) { reaped(p, st); return; }
        usleep(10000);
    }
    kill(-p->pid, SIGKILL);
    int st = 0;
    if (waitpid(p->pid, &st, 0) == p->pid) reaped(p, st);
    else p->done = 1;
}

void proc_free(Proc *p) {
    if (!p) return;
    if (p->fd >= 0) close(p->fd);
    plat_free(p, sizeof *p);
}

/* something handed over and not watched: sh starts it in the background and ends at once */
static void detach(const char *const *argv) {
    const char *args[24] = {"/bin/sh", "-c", "\"$@\" </dev/null >/dev/null 2>&1 &", "sh"};
    int n = 4;
    for (int i = 0; argv[i] && n < 23; i++) args[n++] = argv[i];
    args[n] = 0;
    int pid = spawn(args, "/", 0, 0);
    if (pid > 0) { int st; waitpid(pid, &st, 0); }
}

/* ---------------------------------------------------------------- files and folders */

int sys_exists(const char *path) { return path && path[0] && access(path, 0) == 0; }

i64 sys_mtime(const char *path) {
    i64 st[24];                                      /* struct stat: st_mtimespec.tv_sec at byte 48 */
    if (!path || !path[0] || stat_(path, st) != 0) return 0;
    return st[6];
}

int sys_list(const char *dir, void (*fn)(void *ctx, const char *name, int is_dir), void *ctx) {
    void *d = opendir(dir);
    if (!d) return 0;
    for (;;) {
        const u8 *e = readdir(d);                    /* ino 8, seekoff 8, reclen 2, namlen 2, type 1, name */
        if (!e) break;
        const char *name = (const char *)e + 21;
        if (name[0] == '.') continue;
        fn(ctx, name, e[20] == 4 /* DT_DIR */);
    }
    closedir(d);
    return 1;
}

int sys_mkdirs(const char *path) {
    char p[1024];
    usize n = str_len(path);
    if (n >= sizeof p) return 0;
    mem_copy(p, path, n + 1);
    for (usize i = 1; i <= n; i++)
        if (p[i] == '/' || p[i] == 0) {
            char c = p[i];
            p[i] = 0;
            if (!sys_exists(p)) mkdir(p, 0755);
            p[i] = c;
        }
    return sys_exists(path);
}

const char *sys_home(void) {
    const char *h = getenv("HOME");
    return h ? h : "/";
}

const char *sys_exe_path(void) {
    static char path[1024];
    u32 size = sizeof path;
    if (_NSGetExecutablePath(path, &size) != 0) path[0] = 0;
    return path;
}

const char *sys_config_dir(void) {
    static char dir[1100];
    if (!dir[0]) {
        const char *h = sys_home(), *tail = "/Library/Application Support/Tough Launcher";
        usize n = str_len(h), k = str_len(tail);
        if (n + k < sizeof dir) { mem_copy(dir, h, n); mem_copy(dir + n, tail, k + 1); }
    }
    return dir;
}

f32 sys_ui_scale(void) {
    id screen = O(id)(mac_class("NSScreen"), S("mainScreen"));
    f64 s = screen ? O(f64)(screen, S("backingScaleFactor")) : 1;
    return s >= 1 ? (f32)s : 1;
}

i64 sys_now(void) { return time(0); }

int sys_time_of_day(void) {
    int tm[16] = {0};                                /* struct tm: sec, min, hour first */
    i64 t = time(0);
    if (!localtime_r(&t, tm)) return 0;
    return tm[2] * 3600 + tm[1] * 60 + tm[0];
}

/* ---------------------------------------------------------------- the desktop */

int sys_pick_folder(const char *message, char *out, int cap) {
    id panel = O(id)(mac_class("NSOpenPanel"), S("openPanel"));
    if (!panel) return 0;
    O(void, i8)(panel, S("setCanChooseDirectories:"), 1);
    O(void, i8)(panel, S("setCanChooseFiles:"), 0);
    O(void, i8)(panel, S("setAllowsMultipleSelection:"), 0);
    O(void, id)(panel, S("setMessage:"), mac_str(message));
    if (O(i64)(panel, S("runModal")) != 1) return 0;   /* NSModalResponseOK */
    id url = O(id)(panel, S("URL"));
    const char *s = url ? O(const char *)(O(id)(url, S("path")), S("UTF8String")) : 0;
    usize n = s ? str_len(s) : 0;
    if (!n || n + 1 > (usize)cap) return 0;
    mem_copy(out, s, n + 1);
    return 1;
}

void sys_reveal(const char *path) {
    const char *argv[] = {"/usr/bin/open", "-R", path, 0};
    detach(argv);
}

void sys_terminal(const char *dir) {
    const char *argv[] = {"/usr/bin/open", "-a", "Terminal", dir, 0};
    detach(argv);
}

void sys_edit(const char *file, int line, int col) {
    static const char *const code[] = {               /* an editor that can go to a line */
        "/Applications/Visual Studio Code.app/Contents/Resources/app/bin/code",
        "/Applications/Cursor.app/Contents/Resources/app/bin/cursor",
    };
    char at[1200];
    usize n = str_len(file);
    if (n + 24 < sizeof at && line > 0) {
        mem_copy(at, file, n);
        at[n++] = ':';
        const char *l = str_int(line);
        usize k = str_len(l);
        mem_copy(at + n, l, k);
        n += k;
        if (col > 0) {
            at[n++] = ':';
            const char *c = str_int(col);
            k = str_len(c);
            mem_copy(at + n, c, k);
            n += k;
        }
        at[n] = 0;
        for (usize i = 0; i < sizeof code / sizeof code[0]; i++)
            if (sys_exists(code[i])) {
                const char *argv[] = {code[i], "-g", at, 0};
                detach(argv);
                return;
            }
    }
    const char *argv[] = {"/usr/bin/open", "-t", file, 0};   /* the default text editor */
    detach(argv);
}

void sys_copy(const char *utf8) {
    id pb = O(id)(mac_class("NSPasteboard"), S("generalPasteboard"));
    if (!pb) return;
    O(i64)(pb, S("clearContents"));
    O(i8, id, id)(pb, S("setString:forType:"), mac_str(utf8), mac_str("public.utf8-plain-text"));
}
