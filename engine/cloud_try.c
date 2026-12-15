/*
 * Tough Play Games, on a computer: none (cloud_ready() is -1), so a game made for phones runs here with its saves
 * kept only in its own files. Started with --cloud-test it is a pretend cloud instead, for trying the game's own
 * screens: the player is signed in a second after cloud_start, and the saves are kept in cloud-test.dat next to
 * the program (--cloud-reset forgets them), each read or write answered half a second later.
 * --cloud-answer=out: not signed in until cloud_sign_in, which signs in a second later; =fail: every read and
 * write fails. Achievements are taken and dropped. Everything happens on the game's thread: cloud.c gives it a
 * moment (games_poll) in each call.
 */
#include "tough.h"
#include "cloud.h"

#define SAVES 16
#define FILE_NAME "cloud-test.dat"

static int on;
static i64 ready_at, answer_at;
static int answer_code, answer_len;
static u8 *answer_bytes;                             /* points into a save: sent before anything can change it */
static struct { char name[101]; u8 *data; int len; } saves[SAVES];
static int save_count;

static int word(const char *a, const char *w) {     /* plat_arg gives the rest of the command line */
    while (*w && *a == *w) a++, w++;
    return !*w && (!*a || *a == ' ' || *a == '"');
}
static int answer(const char *w) {
    const char *a = plat_arg("--cloud-answer=");
    return a && word(a, w);
}
static int same(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

/* cloud-test.dat: for each save its name, a line break, its size, a line break, its bytes */
static void keep(void) {
    usize n = 0;
    for (int i = 0; i < save_count; i++) n += 101 + 12 + (usize)saves[i].len;
    u8 *f = plat_alloc(n + 1), *p = f;
    if (!f) return;
    for (int i = 0; i < save_count; i++) {
        const char *len = str_int(saves[i].len);
        usize k = str_len(saves[i].name), m = str_len(len);
        mem_copy(p, saves[i].name, k);
        p[k] = '\n';
        mem_copy(p + k + 1, len, m);
        p[k + 1 + m] = '\n';
        p += k + m + 2;
        mem_copy(p, saves[i].data, (usize)saves[i].len);
        p += saves[i].len;
    }
    plat_write_file(plat_beside_exe(FILE_NAME), f, (usize)(p - f));
    plat_free(f, n + 1);
}

static void load(void) {
    usize size = 0;
    u8 *f = plat_read_file(plat_beside_exe(FILE_NAME), &size), *p = f, *end = f + size;
    while (f && p < end && save_count < SAVES) {
        u8 *a = p;
        while (p < end && *p != '\n') p++;
        if (p >= end || p - a > 100) break;
        usize k = (usize)(p - a);
        p++;
        i64 len = str_to_int((const char *)p);
        while (p < end && *p != '\n') p++;
        p++;
        if (len < 0 || len > CLOUD_MAX || p + len > end) break;
        u8 *data = len ? plat_alloc((usize)len) : 0;
        if (len && !data) break;
        mem_copy(saves[save_count].name, a, k);
        saves[save_count].name[k] = 0;
        if (len) mem_copy(data, p, (usize)len);
        saves[save_count].data = data;
        saves[save_count].len = (int)len;
        save_count++;
        p += len;
    }
    if (f) plat_free(f, size + 1);
}

static int find(const char *name) {
    for (int i = 0; i < save_count; i++)
        if (same(saves[i].name, name)) return i;
    return -1;
}

void games_open(void) {
    on = plat_has_arg("--cloud-test");
    if (!on) { cloud_got_ready(-1); return; }
    if (plat_has_arg("--cloud-reset")) plat_write_file(plat_beside_exe(FILE_NAME), "", 0);
    else load();
    if (answer("out")) cloud_got_ready(-1);
    else ready_at = plat_now_us() + 1000000;
}

void games_sign_in(void) {
    if (!on) { cloud_got_ready(-1); return; }
    ready_at = plat_now_us() + 1000000;
}

static void later(int code, u8 *bytes, int len) {
    answer_code = code;
    answer_bytes = bytes;
    answer_len = len;
    answer_at = plat_now_us() + 500000;
}

void games_read(const char *name) {
    int i = find(name);
    if (answer("fail")) later(CLOUD_FAILED, 0, 0);
    else if (i < 0 || !saves[i].len) later(CLOUD_EMPTY, 0, 0);
    else later(CLOUD_READ, saves[i].data, saves[i].len);
}

void games_write(const char *name, const void *data, int len) {
    if (answer("fail")) { later(CLOUD_FAILED, 0, 0); return; }
    int i = find(name);
    if (i < 0 && save_count == SAVES) { later(CLOUD_FAILED, 0, 0); return; }
    u8 *copy = len ? plat_alloc((usize)len) : 0;
    if (len && !copy) { later(CLOUD_FAILED, 0, 0); return; }
    if (len) mem_copy(copy, data, (usize)len);
    if (i < 0) {
        i = save_count++;
        usize k = str_len(name);
        mem_copy(saves[i].name, name, k + 1);
    } else {
        plat_free(saves[i].data, (usize)saves[i].len);
    }
    saves[i].data = copy;
    saves[i].len = len;
    keep();
    later(CLOUD_WRITTEN, 0, 0);
}

void games_poll(void) {
    if (!on || (!ready_at && !answer_at)) return;
    i64 now = plat_now_us();
    if (ready_at && now >= ready_at) {
        ready_at = 0;
        cloud_got_ready(1);
    }
    if (answer_at && now >= answer_at) {
        answer_at = 0;
        cloud_got_result(answer_code, answer_bytes, answer_len);
    }
}

void games_unlock(const char *id) { (void)id; }
void games_add(const char *id, int steps) { (void)id; (void)steps; }
void games_list(void) {}
