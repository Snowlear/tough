/*
 * Tough platform layer: Windows (x86-64 / ARM64).
 * Uses only the operating system's own DLLs: a window from user32, and gdi32 to
 * copy our finished framebuffer to the screen. No C runtime, no graphics API.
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

IMPORT HANDLE WINAPI GetModuleHandleA(const char *);
IMPORT void   WINAPI Sleep(u32);
IMPORT i32    WINAPI QueryPerformanceCounter(i64 *);
IMPORT i32    WINAPI QueryPerformanceFrequency(i64 *);
IMPORT char  *WINAPI GetCommandLineA(void);
IMPORT HANDLE WINAPI CreateFileA(const char *, u32, u32, void *, u32, u32, HANDLE);
IMPORT i32    WINAPI WriteFile(HANDLE, const void *, u32, u32 *, void *);
IMPORT i32    WINAPI CloseHandle(HANDLE);
IMPORT void  *WINAPI VirtualAlloc(void *, usize, u32, u32);
IMPORT void   WINAPI ExitProcess(u32);
IMPORT i32    WINAPI SetProcessDPIAware(void);
IMPORT i32    WINAPI GetSystemMetrics(i32);
IMPORT u16    WINAPI RegisterClassExA(const WNDCLASSEXA *);
IMPORT HANDLE WINAPI CreateWindowExA(u32, const char *, const char *, u32, i32, i32, i32, i32,
                                     HANDLE, HANDLE, HANDLE, void *);
IMPORT i64    WINAPI DefWindowProcA(HANDLE, u32, u64, i64);
IMPORT i32    WINAPI PeekMessageA(MSG *, HANDLE, u32, u32, u32);
IMPORT i32    WINAPI TranslateMessage(const MSG *);
IMPORT i64    WINAPI DispatchMessageA(const MSG *);
IMPORT void   WINAPI PostQuitMessage(i32);
IMPORT HANDLE WINAPI LoadCursorA(HANDLE, const char *);
IMPORT i32    WINAPI AdjustWindowRect(RECT *, u32, i32);
IMPORT HANDLE WINAPI GetDC(HANDLE);
IMPORT i32    WINAPI GetClientRect(HANDLE, RECT *);
IMPORT i32    WINAPI StretchDIBits(HANDLE, i32, i32, i32, i32, i32, i32, i32, i32, const void *,
                                   const BITMAPINFO *, u32, u32);
IMPORT u32    WINAPI timeBeginPeriod(u32);
IMPORT i32    WINAPI SetStretchBltMode(HANDLE, i32);

static HANDLE hwnd, hdc;
static BITMAPINFO bmi;
static int quit, fb_w, fb_h, client_w = 1, client_h = 1;
static i64 qpc_freq = 1;

static int map_key(u64 vk) {
    if (vk >= 'A' && vk <= 'Z') return KEY_A + (int)(vk - 'A');
    if (vk >= '0' && vk <= '9') return KEY_0 + (int)(vk - '0');
    switch (vk) {
    case 0x1B: return KEY_ESC;   case 0x20: return KEY_SPACE; case 0x0D: return KEY_ENTER;
    case 0x25: return KEY_LEFT;  case 0x27: return KEY_RIGHT; case 0x26: return KEY_UP;
    case 0x28: return KEY_DOWN;  case 0x10: return KEY_SHIFT; case 0x11: return KEY_CTRL;
    case 0x09: return KEY_TAB;   case 0x08: return KEY_BACKSPACE;
    }
    return KEY_NONE;
}

static i64 WINAPI wndproc(HANDLE w, u32 msg, u64 wp, i64 lp) {
    switch (msg) {
    case 0x0002: PostQuitMessage(0); return 0;                                   /* WM_DESTROY */
    case 0x0100: case 0x0104:                                                    /* key down */
        if (!((lp >> 30) & 1)) input_key(map_key(wp), 1);
        if (msg == 0x0100) return 0;
        break;
    case 0x0101: case 0x0105:                                                    /* key up */
        input_key(map_key(wp), 0);
        if (msg == 0x0101) return 0;
        break;
    case 0x0200: case 0x0201: case 0x0202: {                                     /* mouse */
        i16 x = (i16)(lp & 0xFFFF), y = (i16)((lp >> 16) & 0xFFFF);
        input_mouse_move(client_w > 0 ? x * fb_w / client_w : 0, client_h > 0 ? y * fb_h / client_h : 0);
        if (msg == 0x0201) input_mouse_button(1);
        if (msg == 0x0202) input_mouse_button(0);
        return 0;
    }
    }
    return DefWindowProcA(w, msg, wp, lp);
}

int plat_init(const char *title, int w, int h) {
    SetProcessDPIAware();
    timeBeginPeriod(1);
    QueryPerformanceFrequency(&qpc_freq);
    int scale = (GetSystemMetrics(1) * 3 / 4) / h;                               /* SM_CYSCREEN */
    if (scale < 1) scale = 1;
    HANDLE inst = GetModuleHandleA(0);
    WNDCLASSEXA wc = {0};
    wc.cbSize = sizeof wc;
    wc.style = 0x23;                                                             /* OWNDC|HREDRAW|VREDRAW */
    wc.proc = wndproc;
    wc.inst = inst;
    wc.cursor = LoadCursorA(0, (const char *)32512);
    wc.cls = "ToughWindow";
    if (!RegisterClassExA(&wc)) return 0;
    u32 style = 0x10CA0000;                                                      /* visible, caption, sysmenu, minimize */
    RECT r = {0, 0, w * scale, h * scale};
    AdjustWindowRect(&r, style, 0);
    hwnd = CreateWindowExA(0, "ToughWindow", title, style, (i32)0x80000000, (i32)0x80000000,
                           r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    if (!hwnd) return 0;
    hdc = GetDC(hwnd);
    SetStretchBltMode(hdc, 3);         /* COLORONCOLOR: plain pixel scaling, ~2.5x faster than the default */
    bmi.size = 40;
    bmi.width = w;
    bmi.height = -h;                                                             /* top-down rows */
    bmi.planes = 1;
    bmi.bits = 32;
    fb_w = w;
    fb_h = h;
    client_w = w * scale;
    client_h = h * scale;
    return 1;
}

int plat_pump(void) {
    MSG m;
    while (PeekMessageA(&m, 0, 0, 0, 1)) {
        if (m.message == 0x0012) quit = 1;                                       /* WM_QUIT */
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return !quit;
}

void plat_present(const u32 *pixels) {
    RECT r;
    GetClientRect(hwnd, &r);
    client_w = r.right;
    client_h = r.bottom;
    StretchDIBits(hdc, 0, 0, client_w, client_h, 0, 0, fb_w, fb_h, pixels, &bmi, 0, 0x00CC0020);
}

i64 plat_now_us(void) {
    i64 t;
    QueryPerformanceCounter(&t);
    return t / qpc_freq * 1000000 + t % qpc_freq * 1000000 / qpc_freq;
}

void plat_sleep_ms(int ms) { Sleep((u32)ms); }
void *plat_alloc(usize size) { return VirtualAlloc(0, size, 0x3000, 4); }
void plat_exit(int code) { ExitProcess((u32)code); }
int plat_has_arg(const char *flag) { return str_find(GetCommandLineA(), flag) >= 0; }

const char *plat_arg(const char *prefix) {
    const char *cmd = GetCommandLineA();
    int i = str_find(cmd, prefix);
    return i < 0 ? 0 : cmd + i + str_len(prefix);
}

int plat_write_file(const char *path, const void *data, usize size) {
    HANDLE f = CreateFileA(path, 0x40000000, 0, 0, 2, 0x80, 0);                 /* GENERIC_WRITE, CREATE_ALWAYS */
    if (f == (HANDLE)-1) return 0;
    u32 written = 0;
    int ok = WriteFile(f, data, (u32)size, &written, 0);
    CloseHandle(f);
    return ok && written == size;
}

/* process entry point: there is no C runtime, so we start here */
void tough_entry(void) { plat_exit(tough_main()); }
