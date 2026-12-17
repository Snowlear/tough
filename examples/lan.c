/*
 * The local network: every copy of this program on the network (phones on one Wi-Fi, computers, or several
 * copies on one computer) says "here I am" once a second, and lists the others it hears, with how long ago.
 * A click (a tap) sends a "ping" to all of them; each one that hears it answers "pong" to the sender alone.
 *   .\build.ps1 examples\lan.c -Run          (start it two or three times)
 */
#include "tough.h"

#define PORT 47700
#define PEERS 16

typedef struct { u32 id, addr; int port; i64 seen, pongs; } Peer;

static int port;                                     /* the one lan_open got */
static u32 me;                                       /* this copy, random */
static Peer peers[PEERS];
static int npeers;
static i64 pings;

static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 get32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

/* to every copy: the network's broadcast and this computer's own, on each port a copy may have */
static void to_all(const u8 *m, int len) {
    for (int p = PORT; p < PORT + LAN_PORTS; p++) {
        if (p == port) continue;
        lan_send(LAN_BROADCAST, p, m, len);
        lan_send(LAN_LOOPBACK, p, m, len);
    }
}

static Peer *peer(u32 id) {
    for (int i = 0; i < npeers; i++) if (peers[i].id == id) return &peers[i];
    if (npeers == PEERS) return 0;
    mem_set(&peers[npeers], 0, sizeof(Peer));
    peers[npeers].id = id;
    return &peers[npeers++];
}

static void init(void) {
    rand_seed((u64)plat_now_us());
    me = (u32)rand_u64() | 1;
    port = lan_open(PORT);
}

static void update(void) {
    u8 m[64];
    if (port && tough_ticks % 60 == 1) { m[0] = 'H'; put32(m + 1, me); to_all(m, 5); }
    if (port && mouse_hit()) { m[0] = 'P'; put32(m + 1, me); to_all(m, 5); }
    u32 addr;
    int from, n;
    while ((n = lan_recv(m, sizeof m, &addr, &from)) > 0) {
        if (n < 5 || get32(m + 1) == me) continue;   /* our own broadcast, heard back */
        Peer *p = peer(get32(m + 1));
        if (!p) continue;
        p->addr = addr; p->port = from; p->seen = tough_ticks;
        if (m[0] == 'P') { pings++; m[0] = 'O'; put32(m + 1, me); lan_send(addr, from, m, 5); }
        if (m[0] == 'O') p->pongs++;
    }
}

static void draw(void) {
    gfx_vgradient(0, gfx_h, 0x10203A, 0x05080F);
    int y = 16;
    gfx_text(16, y, port ? "LAN: listening on port" : "LAN: no socket", 2, 0xFFFFFF);
    if (port) gfx_text(16 + gfx_text_width("LAN: listening on port ", 2), y, str_int(port), 2, 0x7FE0FF);
    y += 28;
    gfx_text(16, y, "click: ping everyone.  pings heard:", 1, 0xA0B0C0);
    gfx_text(16 + gfx_text_width("click: ping everyone.  pings heard: ", 1), y, str_int(pings), 1, 0xFFE070);
    y += 24;
    for (int i = 0; i < npeers; i++, y += 22) {
        Peer *p = &peers[i];
        i64 ago = (tough_ticks - p->seen) / 60;
        u32 c = ago < 3 ? 0x80FF90 : 0x707070;
        char line[96];
        int k = 0;
        for (int b = 3; b >= 0; b--) {
            const char *s = str_int((p->addr >> (b * 8)) & 255);
            while (*s && k < 80) line[k++] = *s++;
            if (b) line[k++] = '.';
        }
        line[k++] = ':';
        for (const char *s = str_int(p->port); *s && k < 90; ) line[k++] = *s++;
        line[k] = 0;
        gfx_text(16, y, line, 2, c);
        gfx_text(260, y, "pongs", 1, 0xA0B0C0);
        gfx_text(310, y, str_int(p->pongs), 1, 0xFFFFFF);
        gfx_text(360, y, "seen", 1, 0xA0B0C0);
        gfx_text(400, y, str_int(ago), 1, 0xFFFFFF);
    }
}

int tough_main(void) { return tough_run("Tough LAN", 640, 400, init, update, draw); }
