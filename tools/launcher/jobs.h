/* Included by launcher.c. The Android work of every game, side by side and never waited for: each game may have its
 * version read and its APK built, each a program of its own. The window only looks in on them (jobs_tick, once a
 * step), so everything else goes on: playing, building another game, the ADB lists. What two programs would do in
 * one game's folder at once waits its turn: an APK, a version and the build for this computer share build/. */
#define M(en,tr) (words == words_tr ? (tr) : (en))

static Project *job_list[JOB_KINDS][MAXP];           /* queued and running, the oldest first */
static int job_count[JOB_KINDS];
static int engine_warm = 1;                          /* the APK build going on has the engine compiled: others may start */

static struct { Project *p; int run, x64; char dev[96]; } later;   /* a build for this computer, once the folder is free */

static int apk_in_use(const Project *p);             /* being sent to a phone: mobile.h, batch.h */
static int batch_holds(const Project *p);
static void background_text(char *d, usize cap);
static int mobile_holds(const Project *p);

static int job_active(const Project *p, int kind) {
    return p->job[kind].state == JOB_QUEUED || p->job[kind].state == JOB_RUNNING;
}
static int job_running(const Project *p) {
    return p->job[JOB_VERSION].state == JOB_RUNNING || p->job[JOB_APK].state == JOB_RUNNING;
}

/* it must stay where it is while the list of games is read again */
static int project_held(const Project *p) {
    return p == build_of || p == run_of || p == later.p || job_active(p, JOB_VERSION) || job_active(p, JOB_APK) ||
           batch_holds(p) || mobile_holds(p);
}

static void apk_path(const Project *p, char *d, usize cap) {
    join(d, cap, p->out, "android");
    join(d, cap, d, p->name);
    scat(d, cap, ".apk");
}

#if defined(_WIN32)
static const char *bash_path(void) {                 /* Git's bash, or 0 */
    static char bash[1200];
    if (bash[0]) return bash;
    char dir[1024];
    env_path(L"ProgramFiles", dir, sizeof dir);
    join(bash, sizeof bash, dir, "Git/bin/bash.exe");
    if (!sys_exists(bash)) {
        env_path(L"LOCALAPPDATA", dir, sizeof dir);
        join(bash, sizeof bash, dir, "Programs/Git/bin/bash.exe");
    }
    if (!sys_exists(bash)) bash[0] = 0;
    return bash[0] ? bash : 0;
}
#else
static const char *bash_path(void) { return "/bin/bash"; }
#endif

static int apk_limit(void) { return (int)clamp64(plat_cpu_count() / 3, 1, 4); }   /* APKs built at the same time */

static int jobs_running(int kind) {
    int n = 0;
    for (int i = 0; i < job_count[kind]; i++) n += job_list[kind][i]->job[kind].state == JOB_RUNNING;
    return n;
}

static void job_add(Project *p, int kind) {
    if (job_active(p, kind) || job_count[kind] >= MAXP) return;
    Job *j = &p->job[kind];
    mem_set(j, 0, sizeof *j);
    j->state = JOB_QUEUED;
    j->code = -1;
    j->started = plat_now_us();
    job_list[kind][job_count[kind]++] = p;
}

static void job_leave(Project *p, int kind) {        /* out of the list, the others keep their order */
    int n = 0;
    for (int i = 0; i < job_count[kind]; i++) if (job_list[kind][i] != p) job_list[kind][n++] = job_list[kind][i];
    job_count[kind] = n;
    if (kind == JOB_APK && !jobs_running(JOB_APK)) engine_warm = 1;
}

static void job_stop(Project *p, int kind) {
    Job *j = &p->job[kind];
    if (!job_active(p, kind)) return;
    if (j->proc) { proc_stop(j->proc); proc_free(j->proc); j->proc = 0; }
    j->state = JOB_STOPPED;
    job_leave(p, kind);
    if (kind == JOB_APK) log_say(&p->log, K_INFO, M("-- APK build stopped", "-- APK derlemesi durduruldu"), 0, 0);
}

static void job_fail(Project *p, int kind, const char *why) {
    p->job[kind].state = JOB_FAILED;
    log_say(&p->log, K_FAIL, "-- ", why, 0);
    if (kind == JOB_APK) {
        char s[256];
        scpy(s, sizeof s, p->name);
        scat(s, sizeof s, ": ");
        scat(s, sizeof s, why);
        say(s);
        msg_until += 5000000;
    }
}

static void job_launch(Project *p, int kind) {
    Job *j = &p->job[kind];
    /* the cores shared among the APKs that will be built together */
    int together = (int)min64(apk_limit(), job_count[JOB_APK]);
    char cores[16];
    scpy(cores, sizeof cores, str_int(max64(plat_cpu_count() / max64(together, 1), 2)));
    j->started = plat_now_us();
    if (!bash_path()) { job_fail(p, kind, M("Install Git for Windows (Git Bash).", "Git for Windows (Git Bash) kurun.")); return; }
#if defined(__APPLE__)
    char script[1200], n[40] = "TOUGH_JOBS=";
    scat(n, sizeof n, cores);
    join(script, sizeof script, root, "build.sh");
    /* the version is asked by the environment: a game's script may refuse the option */
    const char *ask = kind == JOB_VERSION ? "TOUGH_VERSION_ONLY=1" : "TOUGH_VERSION_ONLY=0";
    const char *own[] = {"/usr/bin/env", ask, n, "/bin/bash", p->own, "--target", "android", "--apk",
                         "--out", p->out, "--name", p->name, 0};
    const char *generic[] = {"/usr/bin/env", ask, n, "/bin/bash", script, p->src, "--target", "android", "--apk",
                             "--out", p->out, "--name", p->name, 0};
    const char *const *args = p->own[0] ? own : generic;
#else
    char script[1200];
    join(script, sizeof script, root, "tools/launcher/build-apk.sh");
    if (!sys_exists(script)) {
        job_fail(p, kind, M("Missing build-apk.sh. Update Tough.", "build-apk.sh eksik. Tough sürümünü güncelleyin."));
        return;
    }
    const char *args[] = {bash_path(), "--login", "-o", "igncr", script, root, p->src, p->out, p->name,
                          p->example ? "example" : "project", kind == JOB_VERSION ? "--tough-version" : "", cores, 0};
#endif
    log_say(&p->log, K_CMD, kind == JOB_VERSION ? "Version: " : "Build APK: ", p->name, 0);
    j->proc = kind == JOB_APK ? proc_start_low(args, p->dir) : proc_start(args, p->dir);   /* a version: a moment's work */
    if (!j->proc) { job_fail(p, kind, W_(T_NO_START)); return; }
    j->state = JOB_RUNNING;
    if (kind == JOB_APK && jobs_running(JOB_APK) == 1) engine_warm = 0;
}

static char *next_word(char **line) {
    char *s = *line;
    while (*s == ' ' || *s == '\t') s++;
    char *end = s;
    while (*end && *end != ' ' && *end != '\t') end++;
    if (*end) *end++ = 0;
    *line = end;
    return s;
}

static i64 whole_number(const char *s) {             /* 0 to about 2^31, or -1 */
    i64 v = 0;
    if (!*s) return -1;
    while (*s) {
        if (*s < '0' || *s > '9' || v > 2147483647) return -1;
        v = v * 10 + *s++ - '0';
    }
    return v;
}

/* "<package> <version code> <rest>", as the engine's Android script says it; the rest is left in *line */
static int job_id(Job *j, char **line) {
    char *id = next_word(line), *code = next_word(line);
    if (!*id || str_len(id) >= sizeof j->id) return 0;
    for (char *c = id; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '_')) return 0;
    scpy(j->id, sizeof j->id, id);
    j->code = whole_number(code);
    return 1;
}

static void job_line(Project *p, int kind) {
    Job *j = &p->job[kind];
    j->line[j->used] = 0;
    j->used = 0;
    char *s = j->line;
    if (starts(s, "TOUGH_PROGRESS ")) {
        s += 15;
        i64 pct = whole_number(next_word(&s));
        if (pct >= 0 && pct < 100) j->progress = (int)pct;
        scpy(j->detail, sizeof j->detail, s);
        return;
    }
    if (starts(s, "TOUGH_ENGINE ready")) { engine_warm = 1; return; }
    log_line(&p->log, s, classify(s));
    if (kind == JOB_VERSION && starts(s, "TOUGH_VERSION ")) {
        s += 14;
        if (job_id(j, &s)) scpy(j->version, sizeof j->version, s);
    } else if (kind == JOB_APK && starts(s, "TOUGH_APK ")) {
        s += 10;
        char file[200];
        scpy(file, sizeof file, p->name);
        scat(file, sizeof file, ".apk");
        Job was = {.code = j->code};
        scpy(was.id, sizeof was.id, j->id);
        if (job_id(j, &s) && !seq(s, file)) { j->code = was.code; scpy(j->id, sizeof j->id, was.id); }   /* another file's */
    }
}

static void job_read(Project *p, int kind, int all) {
    static char buf[1 << 14];
    Job *j = &p->job[kind];
    int n, total = 0;
    while ((all || total < (1 << 18)) && (n = proc_read(j->proc, buf, sizeof buf)) > 0) {
        total += n;
        for (int i = 0; i < n; i++) {
            if (buf[i] == '\n') job_line(p, kind);
            else if (buf[i] != '\r' && j->used < (int)sizeof j->line - 1) j->line[j->used++] = buf[i];
        }
    }
}

static void job_ended(Project *p, int kind, int code) {
    Job *j = &p->job[kind];
    if (j->used) job_line(p, kind);
    proc_free(j->proc);
    j->proc = 0;
    if (kind == JOB_VERSION) {
        if (code || j->code < 0) job_fail(p, kind, M("Cannot read the Android version", "Android sürümü okunamadı"));
        else j->state = JOB_OK;
        return;
    }
    char apk[1400], took[64] = " · ";
    apk_path(p, apk, sizeof apk);
    if (code || !sys_exists(apk)) {
        job_fail(p, kind, code ? M("APK build failed. See log.", "APK derlenemedi. Günlüğe bakın.")
                               : M("APK missing in build/android", "build/android içinde APK bulunamadı"));
        return;
    }
    j->state = JOB_OK;
    seconds(took, sizeof took, plat_now_us() - j->started);
    log_say(&p->log, K_OK, "APK: ", apk, took);
    char s[256];
    scpy(s, sizeof s, M("APK ready: ", "APK hazır: "));
    scat(s, sizeof s, p->name);
    scat(s, sizeof s, took);
    say(s);
}

static void jobs_tick(void) {
    for (int kind = 0; kind < JOB_KINDS; kind++)
        for (int i = 0; i < job_count[kind]; i++) {
            Project *p = job_list[kind][i];
            Job *j = &p->job[kind];
            if (j->state != JOB_RUNNING) continue;
            int code;
            int done = proc_done(j->proc, &code);    /* asked before the last read: nothing written is missed */
            job_read(p, kind, done);
            if (!done) continue;
            job_ended(p, kind, code);
            job_leave(p, kind);
            i--;
        }
    if (later.p && !build_p && !job_running(later.p)) {
        Project *p = later.p;
        char dev[96];
        scpy(dev, sizeof dev, later.dev);
        later.p = 0;
        start_build_for(p, later.run, later.x64, dev);
    }
    for (int kind = 0; kind < JOB_KINDS; kind++) {
        int limit = kind == JOB_APK ? apk_limit() : (int)clamp64(plat_cpu_count(), 2, 8), on = jobs_running(kind);
        for (int i = 0; i < job_count[kind] && on < limit; i++) {
            Project *p = job_list[kind][i];
            if (p->job[kind].state != JOB_QUEUED || job_running(p) || p == build_of || p == later.p) continue;
            if (kind == JOB_APK && apk_in_use(p)) continue;
            if (kind == JOB_APK && on && !engine_warm) break;   /* the first one compiles the engine for all */
            job_launch(p, kind);
            if (p->job[kind].state == JOB_RUNNING) on++;
            else { job_leave(p, kind); i--; }
        }
    }
}

static void jobs_stop_all(void) {
    later.p = 0;
    for (int kind = 0; kind < JOB_KINDS; kind++) while (job_count[kind]) job_stop(job_list[kind][0], kind);
}
