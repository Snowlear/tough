/*
 * Tough platform layer: Windows (x86-64 / ARM64).
 * Uses only the operating system's own DLLs: a window from user32, gdi32 to copy our
 * finished framebuffer to the screen, kernel32 for threads. No C runtime, no graphics API.
 */
#include "tough.h"

#define WINAPI __stdcall
#define IMPORT __declspec(dllimport)
typedef void *HANDLE;
typedef i64 (WINAPI *WNDPROC)(HANDLE, u32, u64, i64);

typedef struct { u32 cbSize, style; WNDPROC proc; i32 clsExtra, wndExtra; HANDLE inst, icon, cursor, brush;
                 const char *menu, *cls; HANDLE iconSm; } WNDCLASSEXA;
typedef struct { HANDLE hwnd; u32 message; u64 wParam; i64 lParam; u32 time; i32 x, y; u32 priv; } MSG;
typedef struct { i32 left, top, right, bottom; } RECT;
typedef struct { u32 size; i32 width, height; u16 planes, bits; u32 compression, imageSize;
                 i32 xppm, yppm; u32 clrUsed, clrImportant; u32 colors[1]; } BITMAPINFO;
typedef struct { u16 arch, reserved; u32 pageSize; void *minAddr, *maxAddr; u64 activeMask;
                 u32 numberOfProcessors, processorType, allocGranularity; u16 level, revision; } SYSTEM_INFO;

IMPORT HANDLE WINAPI GetModuleHandleA(const char *);
IMPORT void   WINAPI Sleep(u32);
IMPORT HANDLE WINAPI LoadLibraryA(const char *);
IMPORT void  *WINAPI GetProcAddress(HANDLE, const char *);
IMPORT i32    WINAPI QueryPerformanceCounter(i64 *);
IMPORT i32    WINAPI QueryPerformanceFrequency(i64 *);
IMPORT void   WINAPI GetSystemTimeAsFileTime(u32 *);
IMPORT char  *WINAPI GetCommandLineA(void);
IMPORT HANDLE WINAPI CreateFileA(const char *, u32, u32, void *, u32, u32, HANDLE);
IMPORT i32    WINAPI WriteFile(HANDLE, const void *, u32, u32 *, void *);
IMPORT i32    WINAPI FlushFileBuffers(HANDLE);
IMPORT i32    WINAPI MoveFileExA(const char *, const char *, u32);
IMPORT i32    WINAPI DeleteFileA(const char *);
IMPORT i32    WINAPI CloseHandle(HANDLE);
IMPORT void  *WINAPI VirtualAlloc(void *, usize, u32, u32);
IMPORT void   WINAPI ExitProcess(u32);
IMPORT void   WINAPI GetSystemInfo(SYSTEM_INFO *);
IMPORT HANDLE WINAPI CreateThread(void *, usize, u32 (WINAPI *)(void *), void *, u32, u32 *);
IMPORT i32    WINAPI WaitOnAddress(volatile void *, void *, usize, u32);
IMPORT void   WINAPI WakeByAddressAll(void *);
IMPORT i32    WINAPI SetProcessDPIAware(void);
IMPORT i32    WINAPI GetSystemMetrics(i32);
IMPORT u16    WINAPI RegisterClassExA(const WNDCLASSEXA *);
IMPORT HANDLE WINAPI CreateWindowExA(u32, const char *, const char *, u32, i32, i32, i32, i32,
                                     HANDLE, HANDLE, HANDLE, void *);
IMPORT i64    WINAPI DefWindowProcA(HANDLE, u32, u64, i64);
IMPORT i32    WINAPI PeekMessageA(MSG *, HANDLE, u32, u32, u32);
IMPORT i32    WINAPI TranslateMessage(const MSG *);
IMPORT i32    WINAPI GetKeyboardState(u8 *);
IMPORT i32    WINAPI ToUnicodeEx(u32 vk, u32 scan, const u8 *state, u16 *out, i32 room, u32 flags, HANDLE layout);
IMPORT HANDLE WINAPI GetKeyboardLayout(u32 thread);
IMPORT i64    WINAPI DispatchMessageA(const MSG *);
IMPORT void   WINAPI PostQuitMessage(i32);
IMPORT HANDLE WINAPI LoadCursorA(HANDLE, const char *);
IMPORT HANDLE WINAPI LoadImageA(HANDLE, const char *, u32, i32, i32, u32);
IMPORT i32    WINAPI AdjustWindowRect(RECT *, u32, i32);
IMPORT HANDLE WINAPI GetDC(HANDLE);
IMPORT i32    WINAPI GetClientRect(HANDLE, RECT *);
IMPORT i32    WINAPI StretchDIBits(HANDLE, i32, i32, i32, i32, i32, i32, i32, i32, const void *,
                                   const BITMAPINFO *, u32, u32);
IMPORT HANDLE WINAPI CreateDIBSection(HANDLE, const BITMAPINFO *, u32, void **, HANDLE, u32);
IMPORT HANDLE WINAPI CreateCompatibleDC(HANDLE);
IMPORT HANDLE WINAPI GetStockObject(i32);
IMPORT HANDLE WINAPI SelectObject(HANDLE, HANDLE);
IMPORT i32    WINAPI BitBlt(HANDLE, i32, i32, i32, i32, HANDLE, i32, i32, u32);
IMPORT i32    WINAPI StretchBlt(HANDLE, i32, i32, i32, i32, HANDLE, i32, i32, i32, i32, u32);
IMPORT i32    WINAPI GdiFlush(void);
IMPORT i32    WINAPI SetStretchBltMode(HANDLE, i32);
IMPORT u32    WINAPI timeBeginPeriod(u32);
IMPORT i32    WINAPI VirtualFree(void *, usize, u32);
IMPORT i32    WINAPI DeleteObject(HANDLE);
IMPORT i64    WINAPI SetWindowLongPtrA(HANDLE, i32, i64);
IMPORT i32    WINAPI SetWindowPos(HANDLE, HANDLE, i32, i32, i32, i32, u32);
IMPORT i32    WINAPI GetWindowRect(HANDLE, RECT *);
IMPORT HANDLE WINAPI MonitorFromWindow(HANDLE, u32);
typedef struct { u32 size; RECT monitor, work; u32 flags; } MONITORINFO;
IMPORT i32    WINAPI GetMonitorInfoA(HANDLE, MONITORINFO *);
IMPORT HANDLE WINAPI SetCapture(HANDLE);
typedef struct { u16 usagePage, usage; u32 flags; HANDLE target; } RAWINPUTDEVICE;
typedef struct { i32 x, y; } POINT;
IMPORT i32    WINAPI RegisterRawInputDevices(const RAWINPUTDEVICE *, u32, u32);
IMPORT u32    WINAPI GetRawInputData(HANDLE, u32, void *, u32 *, u32);
IMPORT i32    WINAPI SetCursorPos(i32, i32);
IMPORT HANDLE WINAPI SetCursor(HANDLE);
IMPORT i32    WINAPI ClientToScreen(HANDLE, POINT *);
IMPORT HANDLE WINAPI GetForegroundWindow(void);
IMPORT i32    WINAPI ReleaseCapture(void);
IMPORT i32    WINAPI ReadFile(HANDLE, void *, u32, u32 *, void *);
IMPORT i32    WINAPI GetFileSizeEx(HANDLE, i64 *);
IMPORT u32    WINAPI GetModuleFileNameA(HANDLE, char *, u32);
IMPORT i32    WINAPI GetUserPreferredUILanguages(u32, u32 *, u16 *, u32 *);

static HANDLE hwnd, hdc, memdc, dib;
static RECT windowed;
static int fullscreen;
#define WINDOW_STYLE 0x10CF0000u     /* visible, overlapped window: resizable, maximize box */
static BITMAPINFO bmi;
static u32 *pixels;
static int quit, fb_w, fb_h, client_w = 1, client_h = 1, use_stretchdibits;
static int dev_dw, dev_dh, edge_w, edge_h;          /* --device=: the window's inside keeps its shape; the frame round it */
static i64 qpc_freq = 1;

static int map_key(u64 vk) {
    if (vk >= 'A' && vk <= 'Z') return KEY_A + (int)(vk - 'A');
    if (vk >= '0' && vk <= '9') return KEY_0 + (int)(vk - '0');
    switch (vk) {
    case 0x1B: return KEY_ESC;   case 0x20: return KEY_SPACE; case 0x0D: return KEY_ENTER;
    case 0x25: return KEY_LEFT;  case 0x27: return KEY_RIGHT; case 0x26: return KEY_UP;
    case 0x28: return KEY_DOWN;  case 0x10: return KEY_SHIFT; case 0x11: return KEY_CTRL;
    case 0x09: return KEY_TAB;   case 0x08: return KEY_BACKSPACE;
    case 0xBB: case 0x6B: return KEY_PLUS;   case 0xBD: case 0x6D: return KEY_MINUS;
    case 0x7A: return KEY_F11;
    }
    if (vk >= 0x60 && vk <= 0x69) return KEY_NUM0 + (int)(vk - 0x60);           /* VK_NUMPAD0..9 */
    return KEY_NONE;
}

static i64 WINAPI wndproc(HANDLE w, u32 msg, u64 wp, i64 lp) {
    switch (msg) {
    case 0x0002: PostQuitMessage(0); return 0;                                   /* WM_DESTROY */
    case 0x0214:                                                                 /* WM_SIZING: a device's screen keeps its shape */
        if (dev_dw > 0 && dev_dh > 0) {
            RECT *r = (RECT *)lp;
            i32 cw = r->right - r->left - edge_w, ch = r->bottom - r->top - edge_h;
            if (wp == 3 || wp == 6) {                                            /* the top or bottom edge: the width follows */
                cw = (i32)((i64)ch * dev_dw / dev_dh);
                r->right = r->left + cw + edge_w;
            } else {                                                             /* a side or a corner: the height follows */
                ch = (i32)((i64)cw * dev_dh / dev_dw);
                if (wp == 4 || wp == 5) r->top = r->bottom - ch - edge_h;        /* a top corner */
                else r->bottom = r->top + ch + edge_h;
            }
            return 1;
        }
        break;
    case 0x0100: case 0x0104: {                                                  /* key down */
        if (!((lp >> 30) & 1)) input_key(map_key(wp), 1);
        /* the letter it types, as the keyboard's layout has it (ğ, ş, ı on a Turkish one), whatever the
         * system's code page: ToUnicodeEx, told (4) to leave the keyboard's state alone */
        u8 state[256];
        u16 out[4];
        if (msg == 0x0100 && GetKeyboardState(state) && !(state[0x11] & 0x80)) {   /* not with Ctrl */
            i32 n = ToUnicodeEx((u32)wp, (u32)(lp >> 16) & 0xFF, state, out, 4, 4, GetKeyboardLayout(0));
            for (i32 i = 0; i < n; i++)
                if (out[i] >= 0x20 && (out[i] < 0xD800 || out[i] > 0xDFFF)) input_text(out[i]);
        }
    }
        if (msg == 0x0100) return 0;
        break;
    case 0x0101: case 0x0105:                                                    /* key up */
        input_key(map_key(wp), 0);
        if (msg == 0x0101) return 0;
        break;
    case 0x0200: case 0x0201: case 0x0202: case 0x0204: case 0x0205: {          /* mouse move, left, right */
        i16 x = (i16)(lp & 0xFFFF), y = (i16)((lp >> 16) & 0xFFFF);
        input_mouse_move(client_w > 0 ? x * fb_w / client_w : 0, client_h > 0 ? y * fb_h / client_h : 0);
        if (msg == 0x0201 || msg == 0x0204) SetCapture(w);                       /* keep getting the drag outside */
        if (msg == 0x0201) input_mouse_button(1);
        if (msg == 0x0202) input_mouse_button(0);
        if (msg == 0x0204) input_mouse_right(1);
        if (msg == 0x0205) input_mouse_right(0);
        if ((msg == 0x0202 || msg == 0x0205) && !(wp & 3)) ReleaseCapture();    /* MK_LBUTTON | MK_RBUTTON */
        return 0;
    }
    case 0x020A: {                                                               /* WM_MOUSEWHEEL, 120 per notch */
        static int acc;
        acc += (i16)((wp >> 16) & 0xFFFF);
        for (; acc >= 120; acc -= 120) input_mouse_wheel(1);
        for (; acc <= -120; acc += 120) input_mouse_wheel(-1);
        return 0;
    }
    case 0x00FF: {                                                               /* WM_INPUT: the mouse's own motion */
        u8 buf[64];
        u32 size = sizeof buf;
        if (GetRawInputData((HANDLE)lp, 0x10000003, buf, &size, 24) == (u32)-1 || size < 48) break;   /* RID_INPUT */
        if (*(u32 *)buf != 0) break;                                             /* RIM_TYPEMOUSE */
        u16 flags = *(u16 *)(buf + 24);
        i32 lx = *(i32 *)(buf + 36), ly = *(i32 *)(buf + 40);
        if (flags & 1) {                                                         /* absolute (a remote desktop, a tablet) */
            static i32 ax, ay, have;
            int vd = flags & 2, sw = GetSystemMetrics(vd ? 78 : 0), sh = GetSystemMetrics(vd ? 79 : 1);
            if (have) input_mouse_delta((int)((i64)(lx - ax) * sw / 65536), (int)((i64)(ly - ay) * sh / 65536));
            ax = lx; ay = ly; have = 1;
        } else input_mouse_delta(lx, ly);
        break;
    }
    case 0x0020:                                                                 /* WM_SETCURSOR: none while looking */
        if (tough_mouse_look && (lp & 0xFFFF) == 1) { SetCursor(0); return 1; }
        break;
    case 0x0008:                                                                 /* WM_KILLFOCUS */
        input_release_all();
        break;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

int plat_init(const char *title, int w, int h) {
    SetProcessDPIAware();
    timeBeginPeriod(1);
    QueryPerformanceFrequency(&qpc_freq);
    const char *s = plat_arg("--scale=");
    int scale = s ? (int)str_to_int(s) : (GetSystemMetrics(1) * 3 / 4) / h;     /* SM_CYSCREEN */
    if (scale < 1) scale = 1;
    HANDLE inst = GetModuleHandleA(0);
    WNDCLASSEXA wc = {0};
    wc.cbSize = sizeof wc;
    wc.style = 0x23;                                                             /* OWNDC|HREDRAW|VREDRAW */
    wc.proc = wndproc;
    wc.inst = inst;
    wc.cursor = LoadCursorA(0, (const char *)32512);
    wc.brush = GetStockObject(4);                                               /* BLACK_BRUSH: dark until the first frame, never white */
    wc.icon = LoadImageA(inst, (const char *)1, 1 /* IMAGE_ICON */, 0, 0, 0x40 /* DEFAULTSIZE */);   /* the game's icon, resource 1, if it has one */
    wc.iconSm = LoadImageA(inst, (const char *)1, 1, GetSystemMetrics(49), GetSystemMetrics(50), 0);   /* SM_CXSMICON, SM_CYSMICON */
    wc.cls = "ToughWindow";
    if (!RegisterClassExA(&wc)) return 0;
    /* Screenshot automation needs a render target, never a visible or active window. */
    u32 style = tough_shot ? WINDOW_STYLE & ~0x10000000u : WINDOW_STYLE; /* WS_VISIBLE */
    RECT r = {0, 0, w * scale, h * scale};
    const char *win = plat_arg("--window=");                                    /* --window=1920x1080 */
    if (win) {
        int x = str_find(win, "x");
        r.right = (i32)str_to_int(win);
        r.bottom = x > 0 ? (i32)str_to_int(win + x + 1) : r.right * h / w;
    }
    i32 at_x = (i32)0x80000000, at_y = (i32)0x80000000;                          /* CW_USEDEFAULT */
    int dw, dh;                                                                  /* a device's screen: its shape, as large as fits */
    if (device_window(GetSystemMetrics(16), GetSystemMetrics(17), &dw, &dh)) {  /* SM_CXFULLSCREEN, SM_CYFULLSCREEN */
        style &= ~0x00010000u;                                                   /* no maximize box: it would stretch it */
        r.right = dw;
        r.bottom = dh;
        dev_dw = dw;
        dev_dh = dh;
    }
    i32 inside_w = r.right, inside_h = r.bottom;
    AdjustWindowRect(&r, style, 0);
    edge_w = r.right - r.left - inside_w;                                        /* the frame and title bar round it */
    edge_h = r.bottom - r.top - inside_h;
    if (dev_dw) {                                                                /* in the middle of the screen */
        at_x = (GetSystemMetrics(0) - (r.right - r.left)) / 2;
        at_y = (GetSystemMetrics(17) + edge_h - (r.bottom - r.top)) / 2;
        if (at_y < 0) at_y = 0;
    }
    hwnd = CreateWindowExA(tough_shot ? 0x08000000u : 0, "ToughWindow", title, style, at_x, at_y,
                           r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    if (!hwnd) return 0;
    RAWINPUTDEVICE mouse = {1, 2, 0, hwnd};                                    /* the mouse's motion, as it moves */
    RegisterRawInputDevices(&mouse, 1, sizeof mouse);
    hdc = GetDC(hwnd);
    SetStretchBltMode(hdc, 3);         /* COLORONCOLOR: plain pixel scaling, much faster than the default */
    client_w = inside_w;
    client_h = inside_h;
    use_stretchdibits = plat_has_arg("--gdi-stretchdibits");
    memdc = CreateCompatibleDC(hdc);
    if (!plat_resize_framebuffer(w, h)) return 0;
    /* the GPU, when there is one, draws frames and also shows CPU-rendered ones; --gdi turns it off */
    if (!plat_has_arg("--gdi")) tough_gpu_ready = gpu_init(hwnd);
    return 1;
}

/* The framebuffer is a DIB section: GDI reads our pixels in place, no copy into the driver first. */
u32 *plat_resize_framebuffer(int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (pixels && w == fb_w && h == fb_h) return pixels;
    GdiFlush();
    if (dib) { DeleteObject(dib); dib = 0; }
    else if (pixels) VirtualFree(pixels, 0, 0x8000);
    pixels = 0;
    bmi.size = 40;
    bmi.width = w;
    bmi.height = -h;                                                             /* top-down rows */
    bmi.planes = 1;
    bmi.bits = 32;
    fb_w = w;
    fb_h = h;
    if (!use_stretchdibits) dib = CreateDIBSection(hdc, &bmi, 0, (void **)&pixels, 0, 0);
    if (dib) SelectObject(memdc, dib);
    else {
        use_stretchdibits = 1;
        pixels = VirtualAlloc(0, (usize)w * h * 4, 0x3000, 4);
    }
    return pixels;
}

u32 *plat_framebuffer(void) { return pixels; }

void plat_view_size(int *w, int *h) {
    RECT r;
    GetClientRect(hwnd, &r);
    client_w = r.right;
    client_h = r.bottom;
    *w = client_w;
    *h = client_h;
}

void plat_fullscreen(int on) {
    if (tough_shot || on == fullscreen) return;
    fullscreen = on;
    if (on) {
        GetWindowRect(hwnd, &windowed);
        MONITORINFO mi = {0};
        mi.size = sizeof mi;
        GetMonitorInfoA(MonitorFromWindow(hwnd, 2), &mi);
        SetWindowLongPtrA(hwnd, -16, 0x90000000);                                /* GWL_STYLE: popup, visible */
        SetWindowPos(hwnd, 0, mi.monitor.left, mi.monitor.top, mi.monitor.right - mi.monitor.left,
                     mi.monitor.bottom - mi.monitor.top, 0x0020 | 0x0040);       /* FRAMECHANGED, SHOWWINDOW */
    } else {
        SetWindowLongPtrA(hwnd, -16, WINDOW_STYLE);
        SetWindowPos(hwnd, 0, windowed.left, windowed.top, windowed.right - windowed.left,
                     windowed.bottom - windowed.top, 0x0020 | 0x0040);
    }
}

int plat_pump(void) {
    MSG m;
    while (PeekMessageA(&m, 0, 0, 0, 1)) {
        if (m.message == 0x0012) quit = 1;                                       /* WM_QUIT */
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    if (tough_mouse_look && GetForegroundWindow() == hwnd && client_w > 0) {   /* the pointer held in the middle */
        POINT c = {client_w / 2, client_h / 2};
        ClientToScreen(hwnd, &c);
        SetCursorPos(c.x, c.y);
    }
    return !quit;
}

void plat_present(void) {
    if (client_w <= 0 || client_h <= 0) return;                                  /* minimized */
    if (tough_gpu_ready) {
        gpu_present(tough_gpu ? 0 : pixels, fb_w, fb_h, client_w, client_h);
        return;
    }
    if (use_stretchdibits)
        StretchDIBits(hdc, 0, 0, client_w, client_h, 0, 0, fb_w, fb_h, pixels, &bmi, 0, 0x00CC0020);
    else if (client_w == fb_w && client_h == fb_h)
        BitBlt(hdc, 0, 0, fb_w, fb_h, memdc, 0, 0, 0x00CC0020);
    else
        StretchBlt(hdc, 0, 0, client_w, client_h, memdc, 0, 0, fb_w, fb_h, 0x00CC0020);
    GdiFlush();                                                                  /* done reading our pixels */
}

i64 plat_now_us(void) {
    i64 t;
    QueryPerformanceCounter(&t);
    return t / qpc_freq * 1000000 + t % qpc_freq * 1000000 / qpc_freq;
}

i64 plat_utc_seconds(void) {
    u32 t[2];                                                                    /* 100 ns steps since 1601, low half first */
    GetSystemTimeAsFileTime(t);
    return (i64)(((u64)t[1] << 32 | t[0]) / 10000000) - 11644473600LL;
}

void plat_sleep_ms(int ms) { Sleep((u32)ms); }
static void crash_no_memory(usize size);
/* --guard: memory for a test. Every block ends where its pages end, with a page behind it that may not be
 * touched, and a freed block keeps its addresses, which are never given out again: a read or a write past
 * a block's end, or of memory that was freed, faults there and then (crash.txt names the place) instead of
 * passing unseen until some other day. Slow and hungry for addresses: for tests only. */
static int guard_mode(void) {
    static int g = -1;
    if (g < 0) g = str_find(GetCommandLineA(), "--guard") >= 0;
    return g;
}
void *plat_alloc(usize size) {
    if (guard_mode()) {
        usize body = ((size ? size : 1) + 4095) & ~(usize)4095;
        u8 *g = VirtualAlloc(0, body + 4096, 0x2000, 1);    /* reserved, nothing of it may be touched */
        if (!g || !VirtualAlloc(g, body, 0x1000, 4)) crash_no_memory(size);   /* ... but the block's own pages */
        return g + ((body - size) & ~(usize)15);
    }
    void *p = VirtualAlloc(0, size, 0x3000, 4);
    for (int i = 0; !p && size && i < 100; i++) {      /* the machine's memory all taken (RAM and page file): */
        Sleep(100);                                     /* another program may give some back */
        p = VirtualAlloc(0, size, 0x3000, 4);
    }
    if (!p && size) crash_no_memory(size);              /* not back in 10 s: the game ends, saying why */
    return p;
}
void plat_free(void *p, usize size) {
    if (!p) return;
    if (guard_mode()) {                                 /* its pages go back, its addresses stay taken */
        usize base = (usize)p & ~(usize)4095;
        VirtualFree((void *)base, ((usize)p - base + size + 4095) & ~(usize)4095, 0x4000);
        return;
    }
    VirtualFree(p, 0, 0x8000);
}
void plat_exit(int code) { ExitProcess((u32)code); }
int plat_has_arg(const char *flag) { return str_find(GetCommandLineA(), flag) >= 0; }

const char *plat_arg(const char *prefix) {
    const char *cmd = GetCommandLineA();
    int i = str_find(cmd, prefix);
    return i < 0 ? 0 : cmd + i + str_len(prefix);
}

typedef struct { u32 cb, faults; usize peak_ws, ws, peak_paged, paged, peak_nonpaged, nonpaged, private_bytes, peak_private; } PROCESS_MEMORY_COUNTERS;
IMPORT i32    WINAPI K32GetProcessMemoryInfo(HANDLE, PROCESS_MEMORY_COUNTERS *, u32);
IMPORT HANDLE WINAPI GetCurrentProcess(void);
usize plat_memory(void) {
    PROCESS_MEMORY_COUNTERS c = {sizeof c, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c) ? c.private_bytes : 0;
}

const char *plat_beside_exe(const char *name) {
    static char full[1024];
    u32 n = GetModuleFileNameA(0, full, 700);
    while (n > 0 && full[n - 1] != '\\' && full[n - 1] != '/') n--;
    usize k = str_len(name);
    if (n + k >= sizeof full) n = 0;
    mem_copy(full + n, name, k + 1);
    return full;
}

/* the first of the languages the user reads Windows in: "tr-TR" gives "tr" */
void plat_keep_awake(int on) { (void)on; }   /* a desktop's screen is the user's to keep */
int plat_open_url(const char *url) {                 /* ShellExecuteA(0, "open", url, ...): shell32 loaded only now */
    static HANDLE (WINAPI *run)(HANDLE, const char *, const char *, const char *, const char *, i32);
    if (!url) return 0;
    if (!run) { HANDLE dll = LoadLibraryA("shell32.dll"); if (dll) *(void **)&run = GetProcAddress(dll, "ShellExecuteA"); }
    return run && (usize)run(0, "open", url, 0, 0, 1) > 32;   /* SW_SHOWNORMAL; above 32: it went */
}
void plat_vibrate(int ms, int strength) { (void)ms; (void)strength; }   /* no motor here */

/* the first UI language as Windows names it: "pt-BR", "zh-Hant-TW", "tr-TR" */
const char *plat_locale(void) {
    static char code[24];
    u16 buf[256];
    u32 n = 0, len = 256;
    if (GetUserPreferredUILanguages(0x8, &n, buf, &len) && n > 0) {
        int k = 0;
        for (; buf[k] && buf[k] < 128 && k < 23; k++) code[k] = (char)buf[k];
        code[k] = 0;
        if (k >= 2) return code;
    }
    return "en";
}

const char *plat_language(void) {
    static char code[3];
    u16 buf[256];
    u32 n = 0, len = 256;
    if (GetUserPreferredUILanguages(0x8, &n, buf, &len) && n > 0 && buf[0] && buf[1] && buf[0] < 128 && buf[1] < 128) {   /* MUI_LANGUAGE_NAME */
        code[0] = (char)(buf[0] | 32);
        code[1] = (char)(buf[1] | 32);
        return code;
    }
    return "en";
}

int plat_write_file(const char *path, const void *data, usize size) {
    HANDLE f = CreateFileA(path, 0x40000000, 0, 0, 2, 0x80, 0);                 /* GENERIC_WRITE, CREATE_ALWAYS */
    if (f == (HANDLE)-1) return 0;
    u32 written = 0;
    int ok = WriteFile(f, data, (u32)size, &written, 0);
    CloseHandle(f);
    return ok && written == size;
}

int plat_write_file_atomic(const char *path, const void *data, usize size, int replace) {
    char tmp[1024];
    usize n = str_len(path);
    i64 stamp;
    if (!n || n + 22 > sizeof tmp || size > 0x7fffffff || !QueryPerformanceCounter(&stamp)) return 0;
    mem_copy(tmp, path, n);
    tmp[n++] = '.';
    for (int i = 0; i < 16; i++) tmp[n++] = "0123456789abcdef"[((u64)stamp >> (i * 4)) & 15];
    mem_copy(tmp + n, ".tmp", 5);
    HANDLE f = CreateFileA(tmp, 0x40000000, 0, 0, 1, 0x80, 0);                /* CREATE_NEW */
    if (f == (HANDLE)-1) return 0;
    u32 written = 0;
    int ok = WriteFile(f, data, (u32)size, &written, 0) && written == size && FlushFileBuffers(f);
    if (!CloseHandle(f)) ok = 0;
    if (ok && MoveFileExA(tmp, path, 8 | !!replace)) return 1;                /* WRITE_THROUGH, optionally REPLACE_EXISTING */
    DeleteFileA(tmp);
    return 0;
}

static void *read_whole(const char *path, usize *size) {
    HANDLE f = CreateFileA(path, 0x80000000, 1, 0, 3, 0x80, 0);                 /* GENERIC_READ, OPEN_EXISTING */
    if (f == (HANDLE)-1) return 0;
    i64 n = 0;
    u8 *p = GetFileSizeEx(f, &n) && n >= 0 ? plat_alloc((usize)n + 1) : 0;
    usize got = 0;
    while (p && got < (usize)n) {
        u32 r = 0, want = (u32)min64(n - (i64)got, 1 << 30);
        if (!ReadFile(f, p + got, want, &r, 0) || r == 0) break;
        got += r;
    }
    CloseHandle(f);
    if (p && got != (usize)n) { plat_free(p, (usize)n + 1); p = 0; }
    if (p && size) *size = (usize)n;
    return p;
}

void *plat_read_file(const char *path, usize *size) {
    int absolute = path[0] == '\\' || path[0] == '/' || (path[0] && path[1] == ':');
    if (!absolute) {                                                             /* next to the program first */
        char full[1024];
        u32 n = GetModuleFileNameA(0, full, 700);
        while (n > 0 && full[n - 1] != '\\' && full[n - 1] != '/') n--;
        usize k = str_len(path);
        if (n > 0 && n + k < sizeof full) {
            mem_copy(full + n, path, k + 1);
            void *p = read_whole(full, size);
            if (p) return p;
        }
    }
    return read_whole(path, size);
}

/* ---------------------------------------------------------------- threads */

int plat_cpu_count(void) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.numberOfProcessors > 0 ? (int)si.numberOfProcessors : 1;
}

typedef struct { void (*fn)(void *); void *arg; } ThreadStart;
static ThreadStart starts[TOUGH_MAX_THREADS];
static int nstarts;

static u32 WINAPI thread_main(void *p) {
    ThreadStart *s = (ThreadStart *)p;
    s->fn(s->arg);
    return 0;
}

int plat_thread_start(void (*fn)(void *), void *arg, usize stack) {
    if (nstarts >= TOUGH_MAX_THREADS) return 0;
    ThreadStart *s = &starts[nstarts++];
    s->fn = fn;
    s->arg = arg;
    /* the stack is committed whole: built without stack probes, a big frame could step over a guard page */
    HANDLE t = CreateThread(0, stack ? stack : 256 * 1024, thread_main, s, 0, 0);
    if (!t) return 0;
    CloseHandle(t);
    return 1;
}

void plat_wait(volatile i32 *addr, i32 seen) { WaitOnAddress(addr, &seen, 4, 0xFFFFFFFF); }
void plat_wake_all(volatile i32 *addr) { WakeByAddressAll((void *)addr); }

/* ---------------------------------------------------------------- sound out: winmm's waveOut
 * A few blocks queued with the device; a thread of its own waits on the device's event and fills each
 * block again as it comes back, from the engine's mixer. No device: 0, and the game goes on silent. */

typedef struct { u16 tag, channels; u32 rate, bytes_per_sec; u16 align, bits, extra; } WAVEFORMATEX;
typedef struct WAVEHDR { char *data; u32 length, recorded; usize user; u32 flags, loops; struct WAVEHDR *next; usize reserved; } WAVEHDR;
IMPORT u32    WINAPI waveOutOpen(HANDLE *, u32, const WAVEFORMATEX *, usize, usize, u32);
IMPORT u32    WINAPI waveOutPrepareHeader(HANDLE, WAVEHDR *, u32);
IMPORT u32    WINAPI waveOutWrite(HANDLE, WAVEHDR *, u32);
IMPORT HANDLE WINAPI CreateEventA(void *, i32, i32, const char *);
IMPORT u32    WINAPI WaitForSingleObject(HANDLE, u32);
IMPORT i32    WINAPI SetThreadPriority(HANDLE, i32);
IMPORT HANDLE WINAPI GetCurrentThread(void);

#define AUDIO_BLOCKS 5
static HANDLE wave_out, wave_event;
static WAVEHDR wave_hdr[AUDIO_BLOCKS];
static void (*wave_fill)(i16 *, int);
static int wave_frames;

static void audio_thread(void *arg) {
    (void)arg;
    SetThreadPriority(GetCurrentThread(), 2);                                   /* THREAD_PRIORITY_HIGHEST: never late */
    for (;;) {
        WaitForSingleObject(wave_event, 100);
        for (int i = 0; i < AUDIO_BLOCKS; i++)
            if (wave_hdr[i].flags & 1) {                                         /* WHDR_DONE: played, fill it again */
                wave_fill((i16 *)wave_hdr[i].data, wave_frames);
                wave_hdr[i].flags &= ~1u;
                waveOutWrite(wave_out, &wave_hdr[i], sizeof(WAVEHDR));
            }
    }
}

int plat_audio_open(int rate, int frames, void (*fill)(i16 *out, int frames)) {
    WAVEFORMATEX f = {1 /* PCM */, 2, (u32)rate, (u32)rate * 4, 4, 16, 0};
    wave_event = CreateEventA(0, 0, 0, 0);
    if (!wave_event || waveOutOpen(&wave_out, 0xFFFFFFFFu /* WAVE_MAPPER */, &f, (usize)wave_event, 0, 0x50000 /* CALLBACK_EVENT */))
        return 0;
    wave_fill = fill;
    wave_frames = frames;
    for (int i = 0; i < AUDIO_BLOCKS; i++) {
        WAVEHDR *h = &wave_hdr[i];
        h->data = plat_alloc((usize)frames * 4);
        h->length = (u32)frames * 4;
        if (!h->data || waveOutPrepareHeader(wave_out, h, sizeof *h)) return 0;
        fill((i16 *)h->data, frames);
        waveOutWrite(wave_out, h, sizeof *h);
    }
    return plat_thread_start(audio_thread, 0, 0);
}

/* process entry point: there is no C runtime, so we start here */
/* ---------------------------------------------------------------- a crash's record
 * A fault nobody handles (a bad pointer, say) ends the game as before, but first appends to crash.txt beside the
 * exe: when, the game's note (tough_crash_note), the command line, the fault's code and address, and the stack -
 * each return address as its module and offset, walked with the unwind tables every x64 module carries. The
 * engine's tools/crashaddr.py turns those into functions and lines with the exe's .pdb. The same record when the
 * machine has no memory left to give (plat_alloc), then the game ends. */
typedef struct { u32 code, flags; void *next; u64 addr; u32 nparams, pad; u64 info[15]; } CrashRecord;
typedef struct { CrashRecord *rec; u8 *ctx; } CrashPointers;
IMPORT void  *WINAPI SetUnhandledExceptionFilter(i32 (WINAPI *)(CrashPointers *));
IMPORT void  *WINAPI RtlLookupFunctionEntry(u64, u64 *, void *);
IMPORT void  *WINAPI RtlVirtualUnwind(u32, u64, u64, void *, void *, void **, u64 *, void *);
IMPORT u32    WINAPI GetModuleFileNameA(HANDLE, char *, u32);
IMPORT void   WINAPI GetLocalTime(u16 *);
IMPORT void   WINAPI RtlCaptureContext(void *);
static char crash_note[256];
static HANDLE crash_file;
void tough_crash_note(const char *s) {
    usize n = 0;
    while (s && s[n] && n < sizeof crash_note - 1) { crash_note[n] = s[n]; n++; }
    crash_note[n] = 0;
}
static void crash_put(const char *t) {                 /* a line at once: what is written stays if the walk faults */
    usize n = 0;
    while (t[n]) n++;
    u32 w;
    if (crash_file != (HANDLE)-1) WriteFile(crash_file, t, (u32)n, &w, 0);
}
static char *crash_hex(char *o, u64 v) {
    *o++ = '0'; *o++ = 'x';
    int k = 60;
    while (k > 0 && !(v >> k & 15)) k -= 4;
    for (; k >= 0; k -= 4) { int d = (int)(v >> k & 15); *o++ = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
    return o;
}
static char *crash_cat(char *o, const char *t) { while (*t) *o++ = *t++; return o; }
static char *crash_mod(char *o, u64 addr, u64 base) {    /* name+0xoffset, or the bare address */
    char path[260];
    u32 n = base ? GetModuleFileNameA((HANDLE)base, path, sizeof path) : 0;
    if (!n) return crash_hex(o, addr);
    u32 b = n;
    while (b > 0 && path[b - 1] != '\\' && path[b - 1] != '/') b--;
    for (u32 i = b; i < n; i++) *o++ = path[i];
    *o++ = '+';
    return crash_hex(o, addr - base);
}
static void crash_begin(void) {                        /* the first thread here writes; any other waits for the end */
    static i32 once;
    if (__atomic_fetch_add(&once, 1, __ATOMIC_ACQ_REL)) for (;;) Sleep(1000);
    char path[300], line[700], *o;
    u32 n = GetModuleFileNameA(0, path, 260);
    while (n > 0 && path[n - 1] != '\\' && path[n - 1] != '/') n--;
    const char *nm = "crash.txt";
    for (int i = 0; nm[i]; i++) path[n++] = nm[i];
    path[n] = 0;
    crash_file = CreateFileA(path, 4 /* FILE_APPEND_DATA */, 1, 0, 4 /* OPEN_ALWAYS */, 0x80, 0);
    u16 st[8];
    GetLocalTime(st);
    o = crash_cat(line, "---- crash ");
    int t[6] = {st[0], st[1], st[3], st[4], st[5], st[6]};
    for (int i = 0; i < 6; i++) {
        if (i) *o++ = i < 3 ? '-' : i == 3 ? ' ' : ':';
        if (i == 0) { *o++ = (char)('0' + t[0] / 1000); *o++ = (char)('0' + t[0] / 100 % 10); }
        *o++ = (char)('0' + t[i] / 10 % 10); *o++ = (char)('0' + t[i] % 10);
    }
    *o++ = 10; *o = 0;
    crash_put(line);
    if (crash_note[0]) { crash_put("note "); crash_put(crash_note); crash_put("\n"); }
    crash_put("command ");
    crash_put(GetCommandLineA());
    crash_put("\n");
}
static void crash_stack(const u8 *regs) {              /* a thread's registers, walked back frame by frame */
    char line[400], *o;
    static u8 ctx[1232 + 16];
    u8 *c = (u8 *)(((usize)ctx + 15) & ~(usize)15);
    for (int i = 0; i < 1232; i++) c[i] = regs[i];
    for (int f = 0; f < 32; f++) {
        u64 rip = *(u64 *)(c + 0xF8), img = 0;
        if (!rip) break;
        void *fn = RtlLookupFunctionEntry(rip, &img, 0);
        o = crash_cat(line, "  ");
        o = crash_mod(o, rip, img);
        *o++ = 10; *o = 0;
        crash_put(line);
        if (fn) {
            void *hd = 0;
            u64 frame = 0;
            RtlVirtualUnwind(0, img, rip, fn, c, &hd, &frame, 0);
        } else {                                         /* a leaf: its return address on top of the stack */
            u64 rsp = *(u64 *)(c + 0x98);
            *(u64 *)(c + 0xF8) = *(u64 *)rsp;
            *(u64 *)(c + 0x98) = rsp + 8;
        }
    }
    if (crash_file != (HANDLE)-1) CloseHandle(crash_file);
}
static char *crash_dec(char *o, u64 v) {
    char t[24];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *o++ = t[--n];
    return o;
}
static void crash_no_memory(usize size) {
    u8 regs[1232 + 16];                                  /* this thread's: another may come here too */
    u8 *c = (u8 *)(((usize)regs + 15) & ~(usize)15);
    RtlCaptureContext(c);
    crash_begin();
    char line[200], *o = crash_cat(line, "out of memory: ");
    o = crash_dec(o, size);
    o = crash_cat(o, " bytes asked, none in 10 s; the game had ");
    o = crash_dec(o, plat_memory() >> 20);
    o = crash_cat(o, " MB");
    *o++ = 10; *o = 0;
    crash_put(line);
    crash_stack(c);
    ExitProcess(3);
}
static i32 WINAPI crash_filter(CrashPointers *ep) {
    crash_begin();
    char line[700], *o;
    const CrashRecord *r = ep->rec;
    u64 exe = (u64)GetModuleHandleA(0), base = 0;
    o = crash_cat(line, "fault ");
    o = crash_hex(o, r->code);
    o = crash_cat(o, " at ");
    RtlLookupFunctionEntry(r->addr, &base, 0);
    o = crash_mod(o, r->addr, base);
    if (r->code == 0xC0000005u && r->nparams >= 2) { o = crash_cat(o, r->info[0] ? " writing " : " reading "); o = crash_hex(o, r->info[1]); }
    o = crash_cat(o, "  exe base ");
    o = crash_hex(o, exe);
    *o++ = 10; *o = 0;
    crash_put(line);
    crash_stack(ep->ctx);
    return 1;                                            /* and the game ends, as before */
}

void tough_entry(void) {
    SetUnhandledExceptionFilter(crash_filter);
    plat_exit(tough_main());
}
