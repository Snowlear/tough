/* Tough example: sending to a server - a small JSON POST over HTTPS, with the network (net_* in tough.h).
 *   click or Space - send one          each send's id and its answer are listed as they come
 * It sends to https://httpbin.org/post, a public echo service, unless it is started with --url=https://...:
 *   .\build.ps1 examples\send.c -Run -RunArgs "--url=https://example.com/stats"
 *   ./build.sh examples/send.c --target android --install            (the manifest asks for INTERNET by itself)
 * Linux has no network: there net_post is 0. */
#include "tough.h"

#define ROWS 10

static const char *url = "https://httpbin.org/post";
static struct { int id, result; } rows[ROWS];
static int count, sent;

static void init(void) {
    const char *a = plat_arg("--url=");
    static char given[512];
    if (a) {                                         /* the rest of the command line: up to a space or a quote */
        usize n = 0;
        while (a[n] && a[n] != ' ' && a[n] != '"' && n + 1 < sizeof given) n++;
        mem_copy(given, a, n);
        given[n] = 0;
        url = given;
    }
}

static void send(void) {
    static char body[64];
    const char *n = str_int(++sent);
    usize k = str_len(n);
    mem_copy(body, "{\"game\":\"tough\",\"n\":", 20);
    mem_copy(body + 20, n, k);
    body[20 + k] = '}';
    int id = net_post(url, "application/json", body, (int)(21 + k));
    if (count == ROWS) {                             /* the oldest goes */
        for (int i = 1; i < ROWS; i++) rows[i - 1] = rows[i];
        count--;
    }
    rows[count].id = id;
    rows[count].result = id ? 0 : -2;                /* -2: net_post said no */
    count++;
}

static void update(void) {
    if (key_hit(KEY_SPACE) || mouse_hit()) send();
    for (int i = 0; i < count; i++)
        if (rows[i].id && !rows[i].result) rows[i].result = net_result(rows[i].id);   /* said once: kept here */
}

static void draw(void) {
    gfx_clear(0x14181F);
    gfx_text_shadow(20, 20, "SEND", 4, 0xFFFFFF);
    gfx_text(20, 60, url, 1, 0xC0C8D8);
    gfx_text(20, 76, "CLICK OR SPACE: SEND ONE", 2, 0x6F7B91);
    for (int i = 0; i < count; i++) {
        int y = 120 + i * 40, r = rows[i].result;
        gfx_rect(20, y, gfx_w - 40, 32, 0x232A36);
        gfx_text(32, y + 9, rows[i].id ? str_int(rows[i].id) : "-", 2, 0xFFFFFF);
        const char *what = r == -2 ? "NOT SENT (NO NETWORK HERE, OR TOO MANY)" : r == -1 ? "FAILED" : r == 0 ? "SENDING..." : str_int(r);
        u32 color = r >= 200 && r < 300 ? 0x7CD992 : r == 0 ? 0xC0C8D8 : 0xE8B27A;
        gfx_text(100, y + 9, what, 2, color);
    }
}

int tough_main(void) { return tough_run("Tough - Send", 480, 560, init, update, draw); }
