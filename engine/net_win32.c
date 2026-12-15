/*
 * Tough network, Windows: WinHTTP, the system's own HTTP (its TLS, its certificates, the machine's proxy).
 * winhttp.dll is loaded at the first send, so nothing more is linked; net.c's sender thread does each send whole,
 * waiting on WinHTTP's plain (synchronous) calls.
 */
#include "tough.h"
#include "net.h"

#define WINAPI __stdcall
#define IMPORT __declspec(dllimport)
typedef void *HANDLE;
typedef u16 wchar;

IMPORT HANDLE WINAPI LoadLibraryA(const char *);
IMPORT void  *WINAPI GetProcAddress(HANDLE, const char *);
IMPORT i32    WINAPI MultiByteToWideChar(u32, u32, const char *, i32, wchar *, i32);

static HANDLE (WINAPI *Open)(const wchar *agent, u32 access, const wchar *proxy, const wchar *bypass, u32 flags);
static i32 (WINAPI *SetTimeouts)(HANDLE, i32 resolve, i32 connect, i32 send, i32 receive);
static i32 (WINAPI *SetOption)(HANDLE, u32 option, void *value, u32 size);
static HANDLE (WINAPI *Connect)(HANDLE session, const wchar *host, u16 port, u32 reserved);
static HANDLE (WINAPI *OpenRequest)(HANDLE connection, const wchar *verb, const wchar *path, const wchar *version,
                                    const wchar *referrer, const wchar **types, u32 flags);
static i32 (WINAPI *SendRequest)(HANDLE, const wchar *headers, u32 headers_len, void *body, u32 len, u32 total, usize context);
static i32 (WINAPI *ReceiveResponse)(HANDLE, void *reserved);
static i32 (WINAPI *QueryHeaders)(HANDLE, u32 what, const wchar *name, void *out, u32 *size, u32 *index);
static i32 (WINAPI *CloseHandle_)(HANDLE);

enum { ACCESS_DEFAULT = 0, ACCESS_AUTOMATIC = 4,     /* the proxy as the system finds it (Windows 8.1 on) */
       FLAG_SECURE = 0x00800000, OPTION_DISABLE = 63, DISABLE_COOKIES = 1, DISABLE_REDIRECTS = 2,
       OPTION_PROTOCOLS = 84, TLS1_2 = 0x800, TLS1_3 = 0x2000,
       QUERY_STATUS = 19, QUERY_NUMBER = 0x20000000, UTF8 = 65001, WAIT_MS = 15000 };

static HANDLE session;                               /* one for every send: the sender thread's alone */

#define GET(fn, name) (*(void **)&(fn) = GetProcAddress(dll, name))

int netio_open(void) {
    HANDLE dll = LoadLibraryA("winhttp.dll");
    if (!dll || !GET(Open, "WinHttpOpen") || !GET(SetTimeouts, "WinHttpSetTimeouts") ||
        !GET(SetOption, "WinHttpSetOption") || !GET(Connect, "WinHttpConnect") ||
        !GET(OpenRequest, "WinHttpOpenRequest") || !GET(SendRequest, "WinHttpSendRequest") ||
        !GET(ReceiveResponse, "WinHttpReceiveResponse") || !GET(QueryHeaders, "WinHttpQueryHeaders") ||
        !GET(CloseHandle_, "WinHttpCloseHandle")) return 0;
    static const wchar agent[] = {'T', 'o', 'u', 'g', 'h', 0};
    session = Open(agent, ACCESS_AUTOMATIC, 0, 0, 0);
    if (!session) session = Open(agent, ACCESS_DEFAULT, 0, 0, 0);   /* before Windows 8.1 */
    if (!session) return 0;
    SetTimeouts(session, WAIT_MS, WAIT_MS, WAIT_MS, WAIT_MS);
    u32 tls = TLS1_2 | TLS1_3;                       /* where 1.3 is not known, 1.2 alone */
    if (!SetOption(session, OPTION_PROTOCOLS, &tls, 4)) {
        tls = TLS1_2;
        SetOption(session, OPTION_PROTOCOLS, &tls, 4);
    }
    return 1;
}

/* UTF-8 to the system's UTF-16, with its 0; 0 when it does not fit */
static int wide(const char *s, int n, wchar *out, int room) {
    int k = n ? MultiByteToWideChar(UTF8, 0, s, n, out, room - 1) : 0;
    if (n && k <= 0) return 0;
    out[k] = 0;
    return 1;
}

int netio_post(const char *url, const char *type, const void *body, int len) {
    static wchar host[256], path[2048], headers[160];
    const char *h = url + 8, *e = h;                 /* past "https://" (net.c has checked it) */
    while (*e && *e != '/' && *e != '?' && *e != '#' && *e != ':') e++;
    u32 port = 443;
    const char *p = e;
    if (*p == ':') {
        port = 0;
        for (p++; *p >= '0' && *p <= '9' && port <= 65535; p++) port = port * 10 + (u32)(*p - '0');
        if (!port || port > 65535) return -1;
    }
    const char *f = p;                               /* the path and the query; the fragment is the client's own */
    while (*f && *f != '#') f++;
    if (h[0] == '[') return -1;                      /* an IPv6 address: not taken here */
    if (!wide(h, (int)(e - h), host, 256) || !host[0]) return -1;
    if (*p == '/') {
        if (!wide(p, (int)(f - p), path, 2048)) return -1;
    } else {                                         /* "https://host?q": the path is "/" */
        path[0] = '/';
        if (!wide(p, (int)(f - p), path + 1, 2047)) return -1;
    }
    static const char head[] = "Content-Type: ";
    int n = 0;
    for (const char *c = head; *c; c++) headers[n++] = (wchar)*c;
    if (!wide(type, (int)str_len(type), headers + n, 160 - n - 2)) return -1;
    while (headers[n]) n++;
    headers[n++] = '\r';
    headers[n++] = '\n';
    headers[n] = 0;

    static const wchar post[] = {'P', 'O', 'S', 'T', 0};
    i32 status = -1;
    HANDLE c = Connect(session, host, (u16)port, 0);
    HANDLE r = c ? OpenRequest(c, post, path, 0, 0, 0, FLAG_SECURE) : 0;
    u32 off = DISABLE_COOKIES | DISABLE_REDIRECTS, size = 4;
    int ok = r && SetOption(r, OPTION_DISABLE, &off, 4) &&
             SendRequest(r, headers, (u32)n, len ? (void *)body : 0, (u32)len, (u32)len, 0) && ReceiveResponse(r, 0) &&
             QueryHeaders(r, QUERY_STATUS | QUERY_NUMBER, 0, &status, &size, 0);
    if (!ok) status = -1;
    if (r) CloseHandle_(r);
    if (c) CloseHandle_(c);
    return status;
}
