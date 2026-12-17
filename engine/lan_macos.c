/*
 * Tough local network, macOS: a UDP socket of libSystem's (the one library a Mac program links), made
 * non-blocking with fcntl, broadcasts allowed, no SO_REUSEADDR (a second copy takes the next port).
 * A Mac's sockaddr_in starts with its own length (sin_len).
 */
#include "tough.h"

int  socket(int domain, int type, int protocol);
int  setsockopt(int fd, int level, int name, const void *value, u32 len);
int  bind(int fd, const void *addr, u32 len);
long sendto(int fd, const void *buf, __SIZE_TYPE__ len, int flags, const void *addr, u32 alen);
long recvfrom(int fd, void *buf, __SIZE_TYPE__ len, int flags, void *addr, u32 *alen);
int  fcntl(int fd, int cmd, ...);
int  close(int fd);
struct ifaddrs { struct ifaddrs *next; char *name; unsigned flags; void *addr, *netmask, *dstaddr, *data; };
int  getifaddrs(struct ifaddrs **list);
void freeifaddrs(struct ifaddrs *list);
int *__error(void);

typedef struct { u8 len, family; u16 port; u32 addr; u8 zero[8]; } Addr;   /* sockaddr_in: network order */
enum { AF_INET = 2, SOCK_DGRAM = 2, SOL_SOCKET = 0xFFFF, SO_BROADCAST = 0x20, SO_NOSIGPIPE = 0x1022,
       F_SETFL = 4, O_NONBLOCK = 4, E_INTR = 4 };

static int sock = -1, bound;

static u16 net16(int v) { return (u16)(((v & 0xFF) << 8) | ((v >> 8) & 0xFF)); }
static u32 net32(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }

static void addr_set(Addr *a, u32 addr, int port) {
    mem_set(a, 0, sizeof *a);
    a->len = sizeof *a;
    a->family = AF_INET;
    a->port = net16(port);
    a->addr = net32(addr);
}

int lan_open(int port) {
    if (sock >= 0) return bound;
    if (port <= 0 || port > 65535 - LAN_PORTS) return 0;
    for (int p = port; p < port + LAN_PORTS; p++) {
        int s = socket(AF_INET, SOCK_DGRAM, 17);
        if (s < 0) return 0;
        i32 yes = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &yes, 4);
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &yes, 4);
        Addr a;
        addr_set(&a, 0, p);
        if (bind(s, &a, sizeof a) == 0 && fcntl(s, F_SETFL, O_NONBLOCK) == 0) {
            sock = s;
            bound = p;
            return p;
        }
        close(s);
    }
    return 0;
}

static int send_one(u32 addr, int port, const void *data, int len) {
    if (sock < 0) return 0;
    Addr a;
    addr_set(&a, addr, port);
    return sendto(sock, data, (__SIZE_TYPE__)len, 0, &a, sizeof a) == len;
}

/* every IPv4 address of an interface that is up: en0 (Wi-Fi), bridge100 (Internet Sharing), ... */
static int find_addresses(u32 *addr, u32 *mask, int max) {
    struct ifaddrs *list = 0;
    int n = 0;
    if (getifaddrs(&list) != 0) return 0;
    for (struct ifaddrs *i = list; i && n < max; i = i->next) {
        const Addr *a = i->addr, *m = i->netmask;
        if (!a || !m || a->family != AF_INET || !(i->flags & 1)) continue;   /* IFF_UP */
        addr[n] = net32(a->addr);
        mask[n] = net32(m->addr);
        n++;
    }
    freeifaddrs(list);
    return n;
}

#include "lan_all.h"

int lan_recv(void *buf, int cap, u32 *addr, int *port) {
    if (sock < 0) return -1;
    for (;;) {
        Addr a;
        u32 alen = sizeof a;
        mem_set(&a, 0, sizeof a);
        long n = recvfrom(sock, buf, (__SIZE_TYPE__)cap, 0, &a, &alen);
        if (n < 0 && *__error() == E_INTR) continue;
        if (n < 0) return 0;                         /* EAGAIN: nothing waiting */
        if (addr) *addr = net32(a.addr);
        if (port) *port = net16(a.port);
        return (int)n;
    }
}

void lan_close(void) {
    if (sock >= 0) close(sock);
    sock = -1;
    bound = 0;
}
