/*
 * Tough local network, Windows: a UDP socket of Winsock's (ws2_32.dll, loaded at lan_open, so nothing more is
 * linked), made non-blocking with ioctlsocket, broadcasts allowed. No SO_REUSEADDR: on Windows it would let a
 * second copy of the game take the same port and steal the first one's datagrams; a copy finds the next port.
 */
#include "tough.h"

#define WINAPI __stdcall
#define IMPORT __declspec(dllimport)
typedef void *HANDLE;
typedef usize SOCKET;
#define NO_SOCKET ((SOCKET)~(usize)0)

IMPORT HANDLE WINAPI LoadLibraryA(const char *);
IMPORT void  *WINAPI GetProcAddress(HANDLE, const char *);

typedef struct { u16 family, port; u32 addr; u8 zero[8]; } Addr;   /* sockaddr_in: port and address in network order */

static i32 (WINAPI *Startup)(u16 version, void *data);
static SOCKET (WINAPI *Socket)(i32 af, i32 type, i32 proto);
static i32 (WINAPI *SetSockOpt)(SOCKET, i32 level, i32 name, const void *value, i32 len);
static i32 (WINAPI *Bind)(SOCKET, const Addr *, i32 len);
static i32 (WINAPI *IoctlSocket)(SOCKET, i32 cmd, u32 *arg);
static i32 (WINAPI *SendTo)(SOCKET, const void *, i32 len, i32 flags, const Addr *, i32 addr_len);
static i32 (WINAPI *RecvFrom)(SOCKET, void *, i32 len, i32 flags, Addr *, i32 *addr_len);
static i32 (WINAPI *CloseSocket)(SOCKET);
static i32 (WINAPI *LastError)(void);
static i32 (WINAPI *Ioctl)(SOCKET, u32 code, void *in, u32 in_len, void *out, u32 out_len, u32 *got, void *ov, void *fn);

enum { AF_INET = 2, SOCK_DGRAM = 2, SOL_SOCKET = 0xFFFF, SO_BROADCAST = 0x20, FIONBIO = (i32)0x8004667E,
       SIO_UDP_CONNRESET = (i32)0x9800000C, WOULDBLOCK = 10035, MSGSIZE = 10040, CONNRESET = 10054 };

static SOCKET sock = NO_SOCKET;
static int bound, loaded;                            /* loaded: 0 not tried, 1 ready, -1 no Winsock */

static u16 net16(int v) { return (u16)(((v & 0xFF) << 8) | ((v >> 8) & 0xFF)); }
static u32 net32(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }

#define GET(fn, name) (*(void **)&(fn) = GetProcAddress(dll, name))

static int load(void) {
    if (loaded) return loaded > 0;
    loaded = -1;
    HANDLE dll = LoadLibraryA("ws2_32.dll");
    if (!dll || !GET(Startup, "WSAStartup") || !GET(Socket, "socket") || !GET(SetSockOpt, "setsockopt") ||
        !GET(Bind, "bind") || !GET(IoctlSocket, "ioctlsocket") || !GET(SendTo, "sendto") ||
        !GET(RecvFrom, "recvfrom") || !GET(CloseSocket, "closesocket") || !GET(LastError, "WSAGetLastError")) return 0;
    GET(Ioctl, "WSAIoctl");                          /* optional */
    static u8 data[1024];                            /* WSADATA (408 bytes on 64-bit) */
    if (Startup(0x0202, data) != 0) return 0;
    loaded = 1;
    return 1;
}

int lan_open(int port) {
    if (sock != NO_SOCKET) return bound;
    if (port <= 0 || port > 65535 - LAN_PORTS || !load()) return 0;
    for (int p = port; p < port + LAN_PORTS; p++) {
        SOCKET s = Socket(AF_INET, SOCK_DGRAM, 17);
        if (s == NO_SOCKET) return 0;
        i32 yes = 1;
        u32 on = 1, off = 0, got = 0;
        SetSockOpt(s, SOL_SOCKET, SO_BROADCAST, &yes, 4);
        /* a datagram sent to a port nobody listens on comes back as "reset" on the next receive: not wanted */
        if (Ioctl) Ioctl(s, (u32)SIO_UDP_CONNRESET, &off, 4, 0, 0, &got, 0, 0);
        Addr a;
        mem_set(&a, 0, sizeof a);
        a.family = AF_INET;
        a.port = net16(p);
        if (Bind(s, &a, sizeof a) == 0 && IoctlSocket(s, FIONBIO, &on) == 0) {
            sock = s;
            bound = p;
            return p;
        }
        CloseSocket(s);
    }
    return 0;
}

static int send_one(u32 addr, int port, const void *data, int len) {
    if (sock == NO_SOCKET) return 0;
    Addr a;
    mem_set(&a, 0, sizeof a);
    a.family = AF_INET;
    a.port = net16(port);
    a.addr = net32(addr);
    return SendTo(sock, data, len, 0, &a, sizeof a) == len;
}

/* every IPv4 address of an interface that is up (SIO_GET_INTERFACE_LIST): INTERFACE_INFO is 76 bytes, flags then
   three 24-byte addresses (the address, its broadcast, its netmask), each a sockaddr_in at its start */
static int find_addresses(u32 *addr, u32 *mask, int max) {
    static u8 info[76 * 32];
    u32 got = 0;
    if (sock == NO_SOCKET || !Ioctl || Ioctl(sock, 0x4004747Fu, 0, 0, info, sizeof info, &got, 0, 0) != 0) return 0;
    int n = 0;
    for (u32 i = 0; i + 76 <= got && n < max; i += 76) {
        const u8 *r = info + i;
        u32 flags = *(const u32 *)r;
        const Addr *a = (const Addr *)(r + 4), *m = (const Addr *)(r + 52);
        if (!(flags & 1) || a->family != AF_INET) continue;              /* IFF_UP */
        addr[n] = net32(a->addr);
        mask[n] = net32(m->addr);
        n++;
    }
    return n;
}

#include "lan_all.h"

int lan_recv(void *buf, int cap, u32 *addr, int *port) {
    if (sock == NO_SOCKET) return -1;
    for (int tries = 0; tries < 64; tries++) {
        Addr a;
        i32 alen = sizeof a;
        mem_set(&a, 0, sizeof a);
        i32 n = RecvFrom(sock, buf, cap, 0, &a, &alen);
        if (n < 0) {
            i32 e = LastError();
            if (e == WOULDBLOCK) return 0;
            if (e == CONNRESET) continue;            /* an old "port unreachable": the next one */
            if (e != MSGSIZE) return 0;
            n = cap;                                 /* bigger than cap: cut */
        }
        if (addr) *addr = net32(a.addr);
        if (port) *port = net16(a.port);
        return n;
    }
    return 0;
}

void lan_close(void) {
    if (sock != NO_SOCKET) CloseSocket(sock);
    sock = NO_SOCKET;
    bound = 0;
}
