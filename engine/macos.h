/*
 * Tough on macOS: what platform_macos.c and gpu_metal.c share.
 *
 * No SDK headers and no frameworks linked: the program links only libSystem (the system's own interface on
 * macOS, as kernel32 is on Windows), and loads the rest - the Objective-C runtime, AppKit, Metal,
 * QuartzCore, AudioToolbox - at run time with dlopen. Objective-C methods are called through objc_msgSend,
 * cast to each method's own C type, as the D3D11 back end calls COM methods through their tables.
 */
#ifndef TOUGH_MACOS_H
#define TOUGH_MACOS_H
#include "tough.h"

typedef void *id;
typedef double f64;
typedef struct { f64 x, y; } MacPoint;
typedef struct { f64 w, h; } MacSize;
typedef struct { MacPoint o; MacSize s; } MacRect;

/* libSystem */
void *dlopen(const char *path, int mode);
void *dlsym(void *handle, const char *name);
#define MAC_RTLD_NOW 2
#define MAC_RTLD_DEFAULT ((void *)-2)

extern void *mac_objc_msgSend;                       /* objc_msgSend */
extern void *mac_objc_msgSend_stret;                 /* x86-64: methods returning a big struct (a rect) */

/* O(R, argument types...)(object, S("selector:"), arguments...): one Objective-C message */
#define O(R, ...) ((R (*)(id, void *, ##__VA_ARGS__))mac_objc_msgSend)
#define S(name) mac_sel(name)

int   mac_runtime(void);                             /* the Objective-C runtime and Foundation; 0 if missing */
void *mac_lib(const char *path);                     /* dlopen, or 0 */
void *mac_sel(const char *name);                     /* sel_registerName */
id    mac_class(const char *name);                   /* objc_getClass */
id    mac_str(const char *utf8);                     /* an NSString, autoreleased */
MacRect mac_rect(id obj, const char *sel);           /* a method returning an NSRect / CGRect */
void  mac_release(id obj);
id    mac_retain(id obj);
void  mac_log(const char *a, const char *b);         /* one line to the standard error */

#endif
