/*
 * Tough local network, Linux (x86-64 and AArch64, the Raspberry Pi): a UDP socket by the kernel's own system
 * calls, as the rest of the Linux platform is (no C library). Non-blocking from the start (SOCK_NONBLOCK),
 * broadcasts allowed, no SO_REUSEADDR (a second copy of the game takes the next port instead of sharing one).
 */
#include "tough.h"

#if defined(__x86_64__)
enum { SYS_ioctl = 16, SYS_close = 3, SYS_socket = 41, SYS_sendto = 44, SYS_recvfrom = 45, SYS_bind = 49, SYS_setsockopt = 54 };
static i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    i64 ret;
    register i64 r10 __asm__("r10") = d;
    register i64 r8 __asm__("r8") = e;
    register i64 r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}
#elif defined(__aarch64__)
enum { SYS_ioctl = 29, SYS_close = 57, SYS_socket = 198, SYS_bind = 200, SYS_sendto = 206, SYS_recvfrom = 207, SYS_setsockopt = 208 };
static i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    register i64 x8 __asm__("x8") = n;
    register i64 x0 __asm__("x0") = a;
    register i64 x1 __asm__("x1") = b;
    register i64 x2 __asm__("x2") = c;
    register i64 x3 __asm__("x3") = d;
    register i64 x4 __asm__("x4") = e;
    register i64 x5 __asm__("x5") = f;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
#else
#error "lan_linux.c: unsupported CPU"
#endif

typedef struct { u16 family, port; u32 addr; u8 zero[8]; } Addr;   /* sockaddr_in: network order */
enum { AF_INET = 2, SOCK_DGRAM = 2, SOCK_NONBLOCK = 0x800, SOCK_CLOEXEC = 0x80000, SOL_SOCKET = 1, SO_BROADCAST = 6,
       E_AGAIN = 11, E_INTR = 4 };

static int sock = -1, bound;

static u16 net16(int v) { return (u16)(((v & 0xFF) << 8) | ((v >> 8) & 0xFF)); }
static u32 net32(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }

int lan_open(int port) {
    if (sock >= 0) return bound;
    if (port <= 0 || port > 65535 - LAN_PORTS) return 0;
    for (int p = port; p < port + LAN_PORTS; p++) {
        i64 s = sys6(SYS_socket, AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 17, 0, 0, 0);
        if (s < 0) return 0;
        i32 yes = 1;
        sys6(SYS_setsockopt, s, SOL_SOCKET, SO_BROADCAST, (i64)&yes, 4, 0);
        Addr a;
        mem_set(&a, 0, sizeof a);
        a.family = AF_INET;
        a.port = net16(p);
        if (sys6(SYS_bind, s, (i64)&a, sizeof a, 0, 0, 0) == 0) {
            sock = (int)s;
            bound = p;
            return p;
        }
        sys6(SYS_close, s, 0, 0, 0, 0, 0);
    }
    return 0;
}

static int send_one(u32 addr, int port, const void *data, int len) {
    if (sock < 0) return 0;
    Addr a;
    mem_set(&a, 0, sizeof a);
    a.family = AF_INET;
    a.port = net16(port);
    a.addr = net32(addr);
    return sys6(SYS_sendto, sock, (i64)data, len, 0, (i64)&a, sizeof a) == len;
}

/* every IPv4 address the kernel has (SIOCGIFCONF lists only interfaces that are up), with its netmask */
typedef struct { char name[16]; union { Addr a; u8 pad[24]; } u; } IfReq;   /* struct ifreq: 40 bytes */
static int find_addresses(u32 *addr, u32 *mask, int max) {
    IfReq req[LAN_NETWORKS * 2];
    struct { i32 len; void *buf; } conf = { (i32)sizeof req, req };     /* struct ifconf */
    if (sock < 0 || sys6(SYS_ioctl, sock, 0x8912, (i64)&conf, 0, 0, 0) < 0) return 0;   /* SIOCGIFCONF */
    int n = 0;
    for (int i = 0; i < conf.len / (int)sizeof(IfReq) && n < max; i++) {
        if (req[i].u.a.family != AF_INET) continue;
        u32 a = net32(req[i].u.a.addr);
        IfReq q = req[i];
        if (sys6(SYS_ioctl, sock, 0x891B, (i64)&q, 0, 0, 0) < 0) continue;  /* SIOCGIFNETMASK */
        addr[n] = a;
        mask[n] = net32(q.u.a.addr);
        n++;
    }
    return n;
}

#include "lan_all.h"

int lan_recv(void *buf, int cap, u32 *addr, int *port) {
    if (sock < 0) return -1;
    for (;;) {
        Addr a;
        u32 alen = sizeof a;
        mem_set(&a, 0, sizeof a);
        i64 n = sys6(SYS_recvfrom, sock, (i64)buf, cap, 0, (i64)&a, (i64)&alen);
        if (n == -E_INTR) continue;
        if (n < 0) return 0;                         /* -EAGAIN: nothing waiting; any other: nothing to give */
        if (addr) *addr = net32(a.addr);
        if (port) *port = net16(a.port);
        return (int)n;
    }
}

void lan_close(void) {
    if (sock >= 0) sys6(SYS_close, sock, 0, 0, 0, 0, 0);
    sock = -1;
    bound = 0;
}
