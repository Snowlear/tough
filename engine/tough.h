/*
 * Tough engine - public API.
 *
 * Freestanding C: no C standard library, no graphics API. Everything the engine
 * needs (memory, math, text, 2D and 3D rendering, threading) is implemented in engine/.
 * The only code that talks to the operating system lives in engine/platform_*.c.
 *
 * Drawing is deferred: gfx_* and g3d_draw() record commands into a frame queue. At the end
 * of the frame (or on gfx_flush()) the screen is split into horizontal bands and every CPU
 * core draws its own bands, running the whole queue in order for those rows.
 */
#ifndef TOUGH_H
#define TOUGH_H

typedef signed char i8;
typedef unsigned char u8;
typedef short i16;
typedef unsigned short u16;
typedef int i32;
typedef unsigned int u32;
typedef long long i64;
typedef unsigned long long u64;
typedef u64 usize;
typedef float f32;

#define TOUGH_STEP_US 16667          /* fixed simulation step: 60 updates per second */
#define FX 65536                     /* 16.16 fixed point: FX == 1.0 */
#define FP 256                       /* 24.8 fixed point used by 2D games */
#define TOUGH_MAX_THREADS 64

/* ---------------------------------------------------------------- keys */
enum {
    KEY_NONE, KEY_ESC, KEY_SPACE, KEY_ENTER, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN,
    KEY_SHIFT, KEY_CTRL, KEY_TAB, KEY_BACKSPACE,
    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
    KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,
    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
    KEY_PLUS, KEY_MINUS, KEY_F11,
    KEY_NUM0, KEY_NUM1, KEY_NUM2, KEY_NUM3, KEY_NUM4, KEY_NUM5, KEY_NUM6, KEY_NUM7, KEY_NUM8, KEY_NUM9,   /* the number pad (Num Lock on) */
    KEY_COUNT
};

/* ---------------------------------------------------------------- platform (platform_*.c) */
int   plat_init(const char *title, int w, int h);   /* window / display for a w*h framebuffer */
u32  *plat_framebuffer(void);                        /* w*h pixels the platform can show cheaply */
u32  *plat_resize_framebuffer(int w, int h);
void  plat_view_size(int *w, int *h);                /* pixels available: window client area or screen */
#ifdef __ANDROID__
#define TOUGH_DENSITY_DPI 1
int   plat_density_dpi(void);                        /* Android logical DPI, 0 if unknown. Game thread only. */
#define TOUGH_LARGE_TEXT 1
int   plat_large_text(void);                         /* Larger Android text requested, cached. Game thread only. */
#define TOUGH_LOCALE_TAG 1
const char *plat_locale_tag(void);                  /* Android app locale including script. Game thread only. */
#define TOUGH_POLL_LOCALE 1
const char *plat_poll_locale(int force);             /* Game thread. New configuration or force, NULL on idle or failure. */
#define TOUGH_PRIVATE_SCREEN 1
void  plat_private_screen(int on);                   /* 1: kept out of the recent apps' picture, screenshots and unprotected displays. Game thread only. */
#define TOUGH_SAFE_INSETS 1
extern int tough_under_cutout;                       /* 1: the frame is the whole window, under the camera too (0: kept clear of it). Set it in tough_main. */
void  plat_safe_insets(int *left, int *top, int *right, int *bottom);   /* the camera's strip at each side of that frame, in plat_view_size's pixels; all 0 while the frame is kept clear. Game thread only. */
#endif
void  plat_fullscreen(int on);
int   plat_pump(void);                               /* process OS events; 0 = quit requested */
void  plat_present(void);                            /* show the framebuffer */
i64   plat_now_us(void);                              /* counts up from some moment: for measuring, never a date */
#define TOUGH_UTC 1
i64   plat_utc_seconds(void);                        /* the wall clock: seconds since 1970-01-01 00:00 UTC, whatever the time zone.
                                                      * The player can set it, so it may jump either way. / 86400: the UTC day */
void  plat_sleep_ms(int ms);
void *plat_alloc(usize size);                        /* zeroed memory; none left on the machine (Windows): it waits
                                                     * 10 s for some, then the game ends with a record in crash.txt */
void  plat_free(void *p, usize size);
int   plat_write_file(const char *path, const void *data, usize size);
#if defined(_WIN32) || defined(__ANDROID__)
#define TOUGH_ATOMIC_WRITE 1
/* Small local saves. Publish only a complete sibling file. With replace=0
 * an existing destination is never overwritten. Returns 1 on success. */
int   plat_write_file_atomic(const char *path, const void *data, usize size, int replace);
#endif
/* Whole file, with a 0 byte after it; 0 if it cannot be read. A relative path is looked for next to
 * the program first, then from the working folder. Give it back with plat_free(p, *size + 1). */
void *plat_read_file(const char *path, usize *size);
int   plat_has_arg(const char *flag);
const char *plat_arg(const char *prefix);           /* text after "--name=" on the command line, or 0 */
const char *plat_beside_exe(const char *name);      /* the full path of a file next to the program (static buffer) */
usize plat_memory(void);                             /* bytes the program has in use (its own, private), 0 if unknown */
const char *plat_locale(void);                      /* the language and its region where known: "pt-BR", "zh-Hant-TW"; "en" if unknown */
const char *plat_language(void);                    /* the user's language, two small letters ("en", "tr"); "en" if unknown */
/* A buzz of the phone's motor: ms long, strength 1 (faint) .. 255 (full). Nothing where there is no motor
 * (a desktop, a television). Call it from the game's own thread (update or draw). On Android the manifest
 * must ask for it: build with --vibrate. */
#define TOUGH_VIBRATE 1
void  plat_vibrate(int ms, int strength);
/* A phone's screen kept on while the game is in front (1, as it starts) or left to dim and lock as the phone's settings
 * say (0). Nothing on a computer. */
void  plat_keep_awake(int on);
/* A web page or a store's page opened by the system, out of the game: Android an Intent (ACTION_VIEW: market://
 * opens Google Play; 0 when no app takes it, so a game can try https:// next), Windows the default browser
 * (ShellExecute), macOS NSWorkspace. 1 sent on its way, 0 not (Linux: always 0). From the game's own thread. */
int   plat_open_url(const char *url);
void  plat_exit(int code);
void  tough_crash_note(const char *s);               /* a line (the build, say) for crash.txt, if the game dies of a fault */
int   plat_cpu_count(void);
int   plat_thread_start(void (*fn)(void *), void *arg, usize stack);   /* 1 on success; stack 0: the usual */
void  plat_wait(volatile i32 *addr, i32 seen);       /* sleep while *addr == seen (may wake spuriously) */
void  plat_wake_all(volatile i32 *addr);

/* Letters typed on a keyboard since the last update step, as UTF-8 ("" none): the layout's own letters (ğ, ş, ı, İ
 * on a Turkish one), shift and AltGr applied; control keys are not in it (Backspace, Enter: key_hit). For a name to
 * be typed in. Windows and macOS; elsewhere always "" (a phone's game draws its own keyboard). */
const char *text_typed(void);
void input_text(u32 codepoint);                     /* platforms: a letter typed */
/* A line of text typed with the device's own keyboard: a name, say. On a phone the system's keyboard (and its
 * own text field, over the game: autocorrect, every language's letters); on a computer the keyboard as it is, the
 * game drawing the text itself. One field at a time. Linked only into a game that calls text_input_begin; on
 * Android only then is the little Java class that shows the keyboard (org.tough.ToughText) put into the package.
 *   text_input_begin(title, initial, max_letters)   opens it (title: what it is for, shown on a phone); 1 opened
 *   text_input_text()    the text now, UTF-8 (follows every key)
 *   text_input_state()   TEXT_EDITING, TEXT_DONE (Enter, the keyboard's Done, OK), TEXT_CANCELLED (Esc, back,
 *                        Cancel); -1 when no field is open
 *   text_input_end()     closes it (and the phone's keyboard) */
enum { TEXT_EDITING = 0, TEXT_DONE = 1, TEXT_CANCELLED = 2 };
int  text_input_begin(const char *title, const char *initial, int max_letters);
#ifdef __ANDROID__
/* Optional newline-separated suggestions, rolled into the field before confirming. */
int text_input_begin_choices(const char *title, const char *initial, int max_letters, const char *choices);
#endif
const char *text_input_text(void);
int  text_input_state(void);
void text_input_end(void);
void text_input_start(const char *initial, int max);   /* engine: textin_*.c */
void text_input_set(const char *utf8);              /* platforms: the whole text (a phone's field) */
void text_input_finish(int state);                  /* platforms: TEXT_DONE or TEXT_CANCELLED */
extern int tough_ti_open;
int  key_down(int key);
int  key_hit(int key);                               /* went down since the last update step */
int  mouse_x(void);                                  /* framebuffer coordinates; may leave the screen while dragging */
int  mouse_y(void);
int  mouse_down(void);                               /* left button */
int  mouse_hit(void);
#define TOUGH_MOUSE_SAMPLES 1
typedef struct { int x, y, down, hit; i64 t; } MouseSample;   /* t: when it happened, on plat_now_us's clock; 0 where the system does not say (all but Android) */
/* Primary drag events in order since the previous update. Borrowed until the end of the step.
 * -1: focus lost, gesture cancelled or buffer full; discard any unfinished stroke. */
int  mouse_samples(const MouseSample **samples);
/* A slow picture brings several update steps at once, and the first of them gets every touch since the last picture.
 * A game that counts how long a touch was held can put each where it belongs: a sample with t > tough_step_time came
 * during a later step, if tough_steps_left says one follows before the next picture. */
#define TOUGH_SAMPLE_TIME 1
extern i64 tough_step_time;                          /* the moment this update step ends at */
extern int tough_steps_left;                         /* update steps that still follow this one before the next picture */
extern i64 tough_input_time;                         /* platforms: the moment of the event being handed over, 0 unknown */
int  mouse_right_down(void);
int  mouse_right_hit(void);
int  mouse_wheel(void);                              /* wheel notches since the last update step, + = away from you */
int  mouse_dx(void);                                 /* the mouse's own motion since the last update step, in its */
int  mouse_dy(void);                                 /* counts, not stopped by the screen's edge: + = right, down */
extern int tough_mouse_look;                         /* 1: looking round with the mouse - the pointer hidden, held in the window */
extern f32 tough_mouse_sens;                         /* mouse_dx / mouse_dy are multiplied by it (1: as the mouse gives them) */
void input_clear_hits(void);
void input_discard_pointer(void);                    /* engine: drop a touch or left click when handing input to a game */
void input_cancel_samples(void);                      /* platform: a cancelled drag, e.g. Android ACTION_CANCEL */
void input_release_all(void);                        /* the window lost focus: nothing stays held down */

/* Fingers on a touch screen (a desktop has none: there the mouse is the only pointer). Finger i of
 * touch_count() is down, or was let go since the last update step (touch_down 0), so a quick tap is still
 * seen once. The first finger down also moves and presses the mouse: a game made for the mouse plays with
 * one finger as it is. */
#define TOUCH_MAX 10
int  touch_count(void);
int  touch_x(int i);                                 /* framebuffer coordinates */
int  touch_y(int i);
int  touch_down(int i);
int  touch_hit(int i);                               /* went down since the last update step */
/* 1 for one update step after the program was put aside (the home button, a call, another window on top
 * of a phone's): the moment to pause. Never on a desktop, where a game goes on behind other windows. */
extern int tough_interrupted;
/* 1 on a television (Android TV / Google TV): no touch screen; the remote's d-pad is the arrow keys, its
 * centre Enter, its back key Esc, and a gamepad's stick and d-pad are the arrow keys too, A Space, B Esc. */
extern int tough_tv;
/* 1 where the screen is touched: a phone or a tablet (Android but not a TV, or one played as with --device=);
 * 0 on a computer. Use it, not the system's name, to show buttons for the thumbs. */
extern int tough_touch_screen;

/* A phone or tablet played on a computer. --device=ID (ID,landscape or ID,portrait; a size such as 1080x2400 for
 * one not in the list) opens the game as if on that device: its frame is the device's screen in pixels, less the
 * cutout's strip (as on Android, where the notch is kept out of the frame), shown in a window of the screen's shape
 * scaled to fit this computer's; the mouse is a finger (no hovering, no right button, no wheel, no looking round),
 * the frame rate is held to the screen's, the screen's rounded corners (and an iPhone's home bar) are laid over
 * the frame, and the GPU starts at a phone's settings (2 samples a pixel, 1024 shadow texels). F11 does nothing:
 * the device's screen is the whole screen. The keyboard still works, for tests. The launcher's "Run as a device"
 * lists them. */
enum { DEV_IOS, DEV_ANDROID };
enum { CUT_NONE, CUT_ISLAND, CUT_NOTCH, CUT_HOLE, CUT_DROP };   /* Dynamic Island, a notch, a punch hole, a drop */
typedef struct {
    const char *id, *name;                           /* "iphone-17-pro", "iPhone 17 Pro" */
    u8 os, tablet, hz, cut;                          /* DEV_*, 1 for a tablet, refreshes a second, CUT_* */
    u16 w, h;                                        /* the screen in pixels, held upright (w < h) */
    u16 inset;                                       /* the cutout's strip at the top edge (held upright), pixels */
    u16 corner;                                      /* the screen's corners: their radius, pixels */
} Device;
extern const Device tough_devices[];                 /* the most played on first, iPhone and Android mixed */
extern const int tough_device_count;
extern const Device *tough_device;                   /* the one played as, or 0 */
extern int tough_device_landscape;                   /* 1: held sideways (the cutout on the left) */
const Device *device_find(const char *id);           /* by its id, or 0 */
/* platforms: the window's inside for the device played as, in the units of avail_w x avail_h (the screen's
 * room): the frame's shape, as large as fits; 0 when no device is played as */
int device_window(int avail_w, int avail_h, int *w, int *h);

/* used by platform layers to feed input */
void input_key(int key, int down);
void input_mouse_move(int x, int y);
void input_mouse_button(int down);
void input_mouse_right(int down);
void input_mouse_wheel(int notches);
void input_mouse_delta(int dx, int dy);
void input_touch(int id, int x, int y, int down);    /* a finger, by the system's number for it: down or moved (1), let go (0) */
void input_touch_move(int id, int x, int y);          /* platform: move a live contact only, ignore an orphan after focus loss */
void input_interrupt(void);                          /* the program was put aside: sets tough_interrupted for a step */

/* ---------------------------------------------------------------- base (base.c) */
void *mem_set(void *dst, int value, usize n);
void *mem_copy(void *dst, const void *src, usize n);
void  mem_fill32(u32 *dst, u32 value, usize count);
usize str_len(const char *s);
int   str_find(const char *hay, const char *needle);
const char *str_int(i64 v);                          /* static buffer */
const char *str_fixed(i64 v, int decimals, i64 scale);   /* v/scale with decimals, static buffer */
i64   str_to_int(const char *s);                     /* leading decimal number, 0 if none */

static inline i64 abs64(i64 a) { return a < 0 ? -a : a; }
static inline i64 min64(i64 a, i64 b) { return a < b ? a : b; }
static inline i64 max64(i64 a, i64 b) { return a > b ? a : b; }
static inline i64 clamp64(i64 v, i64 lo, i64 hi) { return v < lo ? lo : v > hi ? hi : v; }
i64  isqrt(i64 n);
void rand_seed(u64 s);
u64  rand_u64(void);
i64  rand_range(i64 lo, i64 hi);                     /* inclusive */

/* ---------------------------------------------------------------- threads (core.c) */
extern int tough_threads;                            /* threads drawing, main thread included */
/* run fn(ctx, i) for i in [0, count) on every core; returns when all are done */
void tough_parallel(void (*fn)(void *ctx, int i), void *ctx, int count);

/* ---------------------------------------------------------------- 2D (gfx.c) */
extern u32 *gfx_fb;
extern int gfx_w, gfx_h;

/* 0xAARRGGBB pixels. tiles_x * tiles_y > 1 makes a mesh texture an atlas of equal tiles, each repeating
 * on its own; a vertex picks its tile with UV_TILE(n), numbered left to right, top to bottom. gpu_*: engine */
typedef struct { int w, h, opaque; u32 *px; int gpu_x, gpu_y, gpu_ok; void *gpu_tex; int tiles_x, tiles_y; } Image;

void gfx_init(int w, int h);
/* The frame at another size (the engine calls it when the window changes, a tool may). With gfx_keep_old set,
 * the last frame drawn at the old size is left in gfx_old, opaque, for a game that wants to pass from the old
 * picture to the new one: the game owns it, and gives it back with image_free and gfx_old = 0. */
int  gfx_resize(int w, int h);
extern int gfx_keep_old;
extern Image *gfx_old;
void gfx_flush(void);                                /* draw every queued command now */
u32  rgb(i64 r, i64 g, i64 b);
u32  gfx_lerp_color(u32 a, u32 b, i64 t, i64 tmax);
void gfx_clear(u32 color);
void gfx_copy(const u32 *pixels);                    /* whole screen from a w*h buffer */
/* A picture made anew each frame (a map, a video): w*h opaque pixels at (x, y), read when the frame is
 * drawn, so keep them until then. Unlike a sprite it is sent to the GPU every time it is drawn, by the
 * way gfx_copy goes: one such picture a frame is what it is for. */
void gfx_blit(const u32 *pixels, int w, int h, int x, int y);
void gfx_pixel(int x, int y, u32 color);
void gfx_hline(int x0, int x1, int y, u32 color);
void gfx_rect(int x, int y, int w, int h, u32 color);
void gfx_vgradient(int y0, int y1, u32 top, u32 bottom);
void gfx_circle(int cx, int cy, int r, u32 color);
void gfx_shadow(int cx, int cy, int rx, int ry, int alpha);   /* darken an ellipse, alpha 0..256 */
/* For tests: the box, on the screen, round everything drawn between the two (which parts of a HUD overlap);
 * 0 when nothing was. x1, y1 are just past it. */
void gfx_bounds_begin(void);
int gfx_bounds_end(int *x0, int *y0, int *x1, int *y1);
void gfx_ball(int cx, int cy, int r, u32 color);               /* lit sphere */
/* Liquid glass: a rounded box (radius r; r = h/2 a capsule) that bends, blurs and brightens what was drawn under it,
 * lit on its rim like glass. On the GPU, what is under it is the frame as it stood at the frame's first glass (or at
 * the last gfx_glass_refresh): copied once, made smaller, blurred; every glass of the frame reads that one copy, so
 * draw the world and the content first, then the glass, then the labels on it. tint: ARGB, its alpha how much (the
 * colour follows the brightness behind it: gold stays gold on dark and on light). press: 0..1, held down (more bend,
 * more shine, a glow). On the CPU (and Metal): no blur and no bend, a frosted tint and the same rim.
 * flags: GLASS_CLEAR (little blur, for an icon over the picture), GLASS_FROSTED (blur and darken only, no lens, no rim:
 * a panel of content, not a control), GLASS_SOLID (less see-through: 75% filled), GLASS_CONTRAST (90% filled, a 2 px
 * border), GLASS_PLAIN (no colour fringe at the rim: slow phones, battery). */
enum { GLASS_CLEAR = 1, GLASS_CONTRAST = 2, GLASS_FROSTED = 4, GLASS_SOLID = 8, GLASS_PLAIN = 16 };
void gfx_glass(f32 x, f32 y, f32 w, f32 h, f32 r, u32 tint, f32 press, int flags);
void gfx_glass_refresh(void);                       /* the next glass copies the frame again (content drawn since) */
extern f32 gfx_glass_light[2];                      /* where the light comes from, on the screen (x right, y down) */
void gfx_sprite(const Image *img, int x, int y);              /* alpha-blended unless img->opaque */
/* an image's alpha as a mask, stretched over w x h and coloured argb (alpha 0: opaque colour; smooth on
 * the GPU, nearest on the CPU): clouds, glows, anything drawn at many sizes from one picture */
void gfx_sprite_scaled(const Image *img, int x, int y, int w, int h, u32 argb);
void gfx_sprite_tint(const Image *img, int x, int y, u32 argb); /* its alpha only, in this colour (0xAARRGGBB; alpha 0 is opaque) */
int  gfx_text(int x, int y, const char *s, int scale, u32 color);
int  gfx_text_shadow(int x, int y, const char *s, int scale, u32 color);
int  gfx_text_width(const char *s, int scale);
int  gfx_save_bmp(const char *path);

/* Text from real fonts (text.c): font files read at run time - on Windows from C:\Windows\Fonts - with
 * TrueType outlines or CFF ones (.otf; Android's Noto Sans CJK), their variable weights and widths, kerning,
 * any UTF-8 letter they have; drawn smooth at any size, in any colour. */
typedef struct Font Font;
Font *font_open(const char *path);                   /* a .ttf / .otf (or a collection's first face); 0 if it is not there */
/* A collection (.ttc, .otc) holds several faces: Noto Sans CJK's are 0 Japanese, 1 Korean, 2 Simplified
 * Chinese, 3 Traditional Chinese. 0 if the file has no such face. Faces of one file share its bytes. */
Font *font_open_face(const char *path, int face);
int   font_faces(const char *path);                  /* how many faces the file has (a plain font: 1; no font: 0) */
Font *font_style(Font *f, f32 weight, f32 width, f32 slant);   /* a variable font at a weight / width (0: its own); a slant */
int   font_glyph(const Font *f, u32 codepoint);      /* 0: the font has no such letter */
f32   font_cap(const Font *f, f32 px);               /* capitals' height at px pixels to the em */
f32   font_ascent(const Font *f, f32 px);
f32   font_descent(const Font *f, f32 px);
enum { TEXT_SHADOW = 1, TEXT_OUTLINE = 2 };
/* text with its capitals' top at y; fx: a soft shadow or an outline, in fx_color; track: pixels between letters */
int   text_draw(Font *f, f32 px, int x, int y, const char *utf8, u32 color, int fx, u32 fx_color, f32 track);
int   text_width(Font *f, f32 px, const char *utf8, f32 track);
f32   text_widthf(Font *f, f32 px, const char *utf8, f32 track);
Image *text_image(Font *f, f32 px, const char *utf8, f32 track, int *base);   /* to draw into a picture; image_free it */
/* Every script: a font's chain gives the letters it lacks (an Arabic, a Devanagari, a CJK font after a Latin one);
 * Arabic and Hebrew run right to left (numbers and names in them left to right); Arabic's joined forms, the Indic
 * scripts' conjuncts and matras, Khmer, Myanmar, Thai: the font's own OpenType rules (shape.c). */
void  font_fallback(Font *f, Font *fb);              /* fb after f's chain; fb 0: f's chain emptied */
enum { TEXT_AUTO, TEXT_LTR, TEXT_RTL };
void  text_direction(int dir);                       /* the paragraph's direction (TEXT_AUTO: from its first strong letter) */
void  text_language(const char *opentype_tag);       /* "MAR ", "NEP ", "URD ", "FAR "...: a language's own glyphs; 0 none */

Image *image_new(int w, int h);
/* Give an image back, its GPU copy included; like mesh_free, only between frames. Not for sprites. */
void   image_free(Image *img);
void   image_capture(Image *img, int x, int y);     /* copy a screen area (after gfx_flush) */

/* engine internals shared with g3d.c */
typedef struct { u32 *fb; int w, y0, y1; } Band;     /* rows [y0, y1) */
void *gfx_cmd_push(void (*exec)(const Band *, const void *), int ymin, int ymax, usize size);

/* ---------------------------------------------------------------- 3D (g3d.c) */
/* lengths in FX units, angles: 1024 per full turn */
i64 fsin(i64 a);
i64 fcos(i64 a);
i64 fsin_fine(i64 a);                                /* fine angles: 1024 * 256 per turn, smooth */
i64 fcos_fine(i64 a);
static inline i64 fmul(i64 a, i64 b) { return (a * b) >> 16; }

/* Texture coordinates: u, v in FX (1.0 = one texture repeat). uvax says which pose scale multiplies
 * them (UVA_X/Y/Z, or UVA_ONE for none), so a texture keeps its real size on scaled instances.
 * UV_FLAT marks a vertex without texture: triangles touching it use their flat color only. */
enum { UVA_X = 0, UVA_Y = 1, UVA_Z = 2, UVA_ONE = 3, UV_FLAT = 16 };
#define UVAX(u, v) ((u32)(u) | (u32)(v) << 2)
#define UV_TILE(n) ((u32)(n) << 8)                   /* tile of an atlas texture (Image tiles_x, tiles_y) */
typedef struct { i64 x, y, z, nx, ny, nz; i32 u, v; u32 uvax, color; } Vertex;   /* color: 0 = the triangle's */
typedef struct { i32 a, b, c; u32 color; } Tri;
typedef struct {
    int nverts, ntris, cap_v, cap_t;
    Vertex *verts;
    Tri *tris;
    Image *texture;                  /* optional; sides of textured boxes, textured grids. With g3d_sheen on, its
                                        alpha is a sheen (GPU, MAT_PLAIN): 255 matte; lower, that texel mirrors the
                                        world as Fresnel's law gives - 0 a pane of glass, ~230 a road's gloss */
    i64 radius;                      /* engine: bounding sphere */
    void *gpu;                       /* engine: GPU copy, made on first draw */
    void *parts;                     /* engine: a big mesh's triangles in parts, each culled on its own (GPU) */
    u32 material;                    /* MAT_PLAIN, MAT_WATER: waves and reflections on the GPU, ...; | MAT_NO_SHADOW */
} Mesh;
/* Water (GPU only; the CPU draws it plain): the mesh's vertices are its surface at rest, in world
 * orientation and scale. Per vertex, u is the wave strength (0 calm .. 1 open sea) and v the depth in
 * metres (surf breaks in the shallows); the colour is the water's own. */
/* emissive: lit lamps, screens - no light or shade; gloss: paint, glass, metal - lit like plain, with the
 * sun's highlight and a little of the sky in it (GPU; the CPU draws it plain) */
enum { MAT_PLAIN = 0, MAT_WATER = 1, MAT_EMISSIVE = 2, MAT_GLOSS = 3, MAT_GLASS = 4,   /* glass: see-through, drawn last */
       MAT_METAL = 5, MAT_PEARL = 6,                       /* paint: metallic flakes under a clear coat; pearl, its colour turning at a glance */
       MAT_GLOW_ADD = 7,
       MAT_SHADE = 8 };                                        /* a soft shadow laid on the ground: what is behind darkened by the
                                                              vertex's red, 0 none .. 1 black (GPU only; the CPU draws none) */                                     /* glow: its colour added over what is behind it - a lamp's pool of
                                                              light on the street (GPU only; the CPU draws none) */
#define MAT_NO_SHADOW 0x100u                         /* or'ed in: the mesh casts no shadow (ground, flat things) */
/* Where and how a mesh is drawn: m = model->world matrix (with scale), n = rotation for normals,
 * uvs = per-axis scale for textures, tint multiplies every color (0xFFFFFF = none). */
typedef struct { i64 x, y, z; i64 m[9], n[9], uvs[3]; u32 tint, matp; } Pose;   /* matp: 0 the mesh's material, else this draw's + 1 (a car's paint) */

extern i64 g3d_focal;
extern int g3d_tris;                                 /* triangles queued this frame */
extern int g3d_objects, g3d_culled;                  /* meshes drawn / skipped by culling this frame */
extern i64 g3d_px, g3d_py, g3d_pz, g3d_vz;           /* last g3d_project() result */

void  g3d_init(void);
void  g3d_light(i64 x, i64 y, i64 z);
void  g3d_ambient(int a);                            /* 0..256, default 72 */
void  g3d_shadows(int on);                           /* the sun casts shadows (GPU only; off by default) */
void  g3d_sun(i64 strength);                         /* FX: how strong the direct light is (FX full, 0 night) */
/* the sky's colours for what reflects it (water, gloss): the sun's light (white at noon, red low down), the
 * sky overhead and at the horizon (GPU; by default white and from the fog's colour) */
void  g3d_sky(u32 sun_color, u32 zenith, u32 horizon);
/* Draw the cloud deck after the sun and before the land, using the frame's camera
 * and light. Wind in metres/second, cover, rain, daylight and dusk in 0..1.
 * Quality 1 or 2. Returns zero for a renderer without the volume pass. */
int   g3d_clouds(f32 low, f32 mid, f32 high, f32 rain, f32 wind_x, f32 wind_z, f32 day, f32 dusk, int quality);
/* The ambient light by the way a surface faces (GPU): what faces the sky takes `up`, what faces the ground `down`,
 * a wall between them half of each; 0x808080 is the ambient as g3d_ambient gives it (the default for both), so
 * 0xA0B0C8 over 0x606050 lights the shady side of a street by the blue sky above and dims what hangs over it. */
void  g3d_ambient_sky(u32 up, u32 down);
/* How wet the world is, 0 dry .. 1 after a downpour (GPU): what faces up mirrors the sky, in pools where the
 * ground dips, as a textured surface's sheen (its texture's alpha, see Mesh) shows it. */
void  g3d_wet(f32 wet);
/* A grain laid over textured surfaces near the eye, in the world's own place so it never swims: what faces up
 * takes the image's red, a wall its green, each 0x80 meaning as it is (darker below, lighter above); one repeat
 * every `metres`, a coarser copy across it so it never shows its tiling, gone by ~45 m (GPU, MAT_PLAIN).
 * Asphalt's stones and a plaster's grain where a texture of the whole facade or street is too coarse. 0: none. */
void  g3d_detail(Image *grain, f32 metres);
extern Image *g3d_detail_img;                        /* (engine) the grain the GPU binds */
/* The frame's grade, as a film's (GPU, the world only: the sky and the 2D as they are): contrast 0 none .. 1 an S
 * through the mid-tones; saturation 1 as it is, lower greyer; warmth 0 none, + the light warm and the shade cool,
 * - all cooler (a night's). All 0, 1, 0: off (the default). */
void  g3d_grade(f32 contrast, f32 saturation, f32 warmth);
/* Air between the eye and what is far (GPU): it fades toward the fog's colour by 1 - e^(-km * per_km), never past
 * `most`, over the linear fog (g3d_fog) - the town's blocks a kilometre off a little blue, the hills paler. 0: none. */
void  g3d_haze(f32 per_km, f32 most);
/* Mesh textures' alpha read as a sheen (see Mesh; GPU): off by default, so a texture painted with rgb() (alpha 0)
 * stays matte. On, every texel of every mesh texture must give its alpha: 0xFF000000 | colour for matte. */
void  g3d_sheen(int on);
/* what paint, glass and chrome mirror (OpenGL ES and Metal): 0 the street - sky, a town's roofline, the road; 1 a studio -
 * a dark room, strips of light overhead (a showroom) */
void  g3d_env(int studio);
/* the fog where the sky behind it is a gradient down the screen: top at the screen's top row, the fog's
 * colour from horizon_y (a share of the screen's height, from the top) down; horizon_y 0: one colour (GPU) */
void  g3d_fog_sky(u32 top, f32 horizon_y);
/* Lights of their own - headlamps, lamps - for this frame (the GPU draws them; up to G3D_LIGHTS, the
 * nearest first; no shadows): where it is (world metres), the way a spot points (0, 0, 0: a point light,
 * all round), how far it reaches, its cone (cosines of the inner and outer half angles), colour and
 * strength (1: as bright as the sun's direct light on a surface facing it). */
#define G3D_LIGHTS 24
void  g3d_add_light(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 range, f32 cos_in, f32 cos_out, u32 color, f32 strength);
/* Lights a game keeps - a town's street lamps - given once (the same arguments; their id back), all scaled
 * by g3d_static_lights_scale (0: off, by day). With D3D11 these and the frame's own are drawn per pixel, as many
 * as reach it, through a grid of the lights round the eye (tough_light_grid: 0 off, 1..3 out to 150, 300,
 * 600 m); elsewhere, and with the grid off, the nearest G3D_LIGHTS of both as before. */
int   g3d_static_light(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, f32 range, f32 cos_in, f32 cos_out, u32 color, f32 strength);
void  g3d_static_lights_clear(void);
void  g3d_static_lights_scale(f32 k);
void  g3d_static_light_scale(int id, f32 k);         /* one of them: 0 off (a lamp knocked down), 1 as given */
extern int tough_light_grid;
extern int g3d_grid_lights;                          /* the last frame's lights in the grid */
/* The scene's light beyond white (D3D11): kept in a float target and rolled off smoothly to the screen's at the
 * end of the 3D, what is brighter than white blooming round it. tough_hdr 0: as before (clipped at white);
 * tough_bloom 0: no bloom. g3d_exposure: the 3D's light times exposure, what glows (lit signs, windows, lamps'
 * heads, glows) times emissive instead; 1, 1 by day. */
extern int tough_hdr, tough_bloom;
void  g3d_exposure(f32 exposure, f32 emissive);
void  gpu_scene_end(void);                           /* the 3D is done: its light to the screen's (gfx.c) */
void  g3d_fog(u32 color, i64 start, i64 end);        /* distances in FX; beyond `end` nothing is drawn */
/* Fog banks (GPU only): up to G3D_FOG_BANKS rectangles of the ground plane (world metres) where a game's
 * world ends; a point inside one is fogged by how deep in it is, all fog `ramp` metres in, as well as by its
 * distance (whichever is more). Within some 200 m of the eye they thin out, so what flies over stays clear.
 * x1 <= x0 turns bank i off. */
#define G3D_FOG_BANKS 6
void  g3d_fog_bank(int i, f32 x0, f32 z0, f32 x1, f32 z1, f32 ramp);
void  g3d_set_fov(int degrees);                      /* vertical field of view, 20..120; 0: the classic ~58 degrees */
extern int g3d_lights_max;                           /* how many of the frame's own lights are drawn (0..G3D_LIGHTS) */
void  g3d_begin(void);                               /* clear the depth buffer */
#define TOUGH_CPU_DEPTH 1
/* After gfx_flush on the CPU: gfx_w * gfx_h reciprocal view depths, 0 for empty. Borrow until next frame. */
const f32 *g3d_cpu_depth(void);                      /* null on GPU or if the buffer has no matching size */
void  g3d_camera(i64 tx, i64 ty, i64 tz, i64 yaw, i64 pitch, i64 dist);   /* orbit around a target */
void  g3d_camera_free(i64 x, i64 y, i64 z, i64 yaw, i64 pitch);          /* stand at a point; fine angles */
void  g3d_camera_lookat(i64 ex, i64 ey, i64 ez, i64 tx, i64 ty, i64 tz);  /* eye looking at a target */
i64   g3d_camera_yaw(void);                          /* fine angles */
i64   g3d_camera_pitch(void);
int   g3d_project(i64 x, i64 y, i64 z);
/* returns 0 when the mesh was outside the view and skipped */
int   g3d_draw(const Mesh *m, i64 px, i64 py, i64 pz, i64 sx, i64 sy, i64 sz, i64 rx, i64 ry);
int   g3d_draw_pose(const Mesh *m, const Pose *p);
int   g3d_visible(i64 x, i64 y, i64 z, i64 radius);   /* sphere test, for skipping whole groups */
/* position, model-space scale, yaw / pitch / roll in fine angles (roll > 0 banks right); tint = white */
void  pose_set(Pose *p, i64 x, i64 y, i64 z, i64 sx, i64 sy, i64 sz, i64 yaw, i64 pitch, i64 roll);
i64   fatan2_fine(i64 y, i64 x);                     /* angle of (x, y), fine units */
f32   tough_sqrtf(f32 x);

/* ---------------------------------------------------------------- physics in the ground plane (phys.c) */
/* Rigid bodies seen from above: oriented boxes with a mass and a moment of inertia, colliding with
 * impulses (restitution along the contact normal, friction across it, the turn a hit off the centre
 * gives). Metres, kilograms, seconds, radians; heading 0 along +z, growing towards +x; mass 0: fixed. */
typedef struct {
    f32 x, z, yaw;                   /* where; heading */
    f32 vx, vz, w;                   /* velocity; turning, radians a second, the sense yaw grows */
    f32 hl, hw;                      /* half length (along the heading), half width */
    f32 mass, inertia;               /* kg; kg m^2 */
} Body2;
typedef struct { f32 nx, nz, px, pz, depth; } Contact2;   /* normal from a to b, the point, how deep */
f32   body2_inertia(f32 mass, f32 hl, f32 hw);       /* a solid box's */
void  body2_point_velocity(const Body2 *b, f32 px, f32 pz, f32 *vx, f32 *vz);
int   body2_contact(const Body2 *a, const Body2 *b, Contact2 *c);   /* 1 if the boxes overlap */
/* impulses and a push apart; returns the normal impulse (N s): how hard the hit was */
f32   body2_collide(Body2 *a, Body2 *b, const Contact2 *c, f32 restitution, f32 friction);

Mesh *mesh_new(int maxv, int maxt);                  /* capacities grow as needed */
/* Give a mesh back, GPU copy included. Only between frames: in update(), or in draw() before it is
 * drawn again; a mesh drawn this frame stays in use until the frame is shown. */
void  mesh_free(Mesh *m);
int   mesh_vertex(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz);
int   mesh_vertex_uv(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz, i64 u, i64 v, u32 uvax);
void  mesh_tri(Mesh *m, int a, int b, int c, u32 color);
void  mesh_vertex_color(Mesh *m, int v, u32 color);      /* a colour of its own: smooth across triangles */
/* building blocks; corner points are FX triples, clockwise seen from outside */
void  mesh_add_tri(Mesh *m, const i64 *a, const i64 *b, const i64 *c, u32 color);
void  mesh_add_quad(Mesh *m, const i64 *a, const i64 *b, const i64 *c, const i64 *d, u32 color);
void  mesh_add_box(Mesh *m, i64 x0, i64 y0, i64 z0, i64 x1, i64 y1, i64 z1, u32 side, u32 top);
void  mesh_add_box_tex(Mesh *m, i64 x0, i64 y0, i64 z0, i64 x1, i64 y1, i64 z1, u32 side, u32 top,
                       i64 tile_w, i64 tile_h);       /* sides textured, one repeat per tile_w x tile_h */
Mesh *mesh_grid(int n, i64 size, u32 color, int textured);   /* n x n cells, one texture repeat per cell */
Mesh *mesh_sphere(int stacks, int slices, u32 c1, u32 c2);
Mesh *mesh_floor(int n, i64 size, u32 c1, u32 c2);
Mesh *mesh_box(u32 side, u32 roof);                  /* 1x1x1, standing on y = 0 */
void  g3d_frame_reset(void);                         /* called by the engine after each flush */

/* ---------------------------------------------------------------- GPU back end (gpu_*.c)
 * The command queue is the same for both renderers: on the GPU, gfx.c turns 2D commands into quads
 * and g3d.c turns meshes into instanced draws. Meshes and images are uploaded on first use; change
 * them before their first draw. Custom commands made with gfx_cmd_push run on the CPU renderer only. */
extern int tough_gpu;                                /* 1: the GPU draws this frame (key G toggles) */
extern int tough_gpu_ready;                          /* a GPU device exists; it also shows CPU frames */
extern const char *tough_gpu_name;
extern int tough_msaa;                               /* samples per pixel on the GPU: 1, 2, 4 (the default; 2 on Android) or 8; may change any time */
int  gpu_msaa_max(void);                             /* the most samples this GPU smooths edges with (1: none) */
extern f32 tough_shadow_far;                         /* the far shadow cascade reaches this far round the camera, metres (420;
                                                        more up high): nearer, fewer things cast shadows into it */
extern int tough_upload_us;                          /* GPU copies made while drawing: at most this long a frame (6000; 0: no
                                                        limit; tests taking pictures have none); a mesh past it is drawn a
                                                        frame or two later, so no frame can stall on copies */
int  gpu_uploads_deferred(void);                     /* meshes the last frame left without a copy, past tough_upload_us */
int  g3d_prefetch_full(void);                        /* the last frame's prefetch ran out of its time: there was more */
extern int tough_prefetch_us;                        /* each frame up to this long (2000) goes to making GPU copies of meshes
                                                        out of view but within reach, so turning round finds them ready */
extern int tough_shadow_size;                        /* texels across each of the sun's two shadow cascades: 1024 (default on Android), 2048 (default), 4096 */
extern int tough_wireframe;                          /* 1: the 3D drawn as its triangles' edges (GPU; a test) */
extern int gpu_draw_calls;                           /* draw calls the GPU was given for the last frame */
extern int gpu_volume_ready;
extern int gpu_atlas_fill;                           /* how full the 2D pictures' atlas is, % of its rows (D3D11; else 0) */

typedef struct { f32 x, y, u, v, px, py, pw, ph; u32 color, mode; } GpuQuadVertex;    /* color: RGBA8 */
/* light.w: 0 untextured, else the texture's tiles_x; scale.w: its tiles_y */
/* world.xyz: the pose's position (metres), world.w: the mesh's material */
typedef struct { f32 r0[4], r1[4], r2[4], light[4], tint[4], scale[4], world[4]; } GpuInstance;
/* vi0..2: the camera's rotation, view to world; lightw: towards the sun; sr, su, sf, sc: the two shadow
 * cascades' axes (scaled to -1..1) and centres, relative to the camera */
/* nl: how many lights, how far from the camera the farthest reaches; lp, ld, lc: each light's place (view space) and reach, the way it points and the
 * cosine of its outer cone, its colour (times strength) and the cosine of its inner cone */
typedef struct { f32 inv_w, inv_h, fx, fy, near_z, fog_s, fog_e, ambient, fog[4], time, sun, shadows, stexel;   /* stexel: 1 / the shadow map's size */
                 f32 vi0[4], vi1[4], vi2[4], lightw[4], sr[2][4], su[2][4], sf[2][4], sc[2][4];
                 f32 sunc[4], skyz[4], skyh[4];          /* the sun's colour; the sky overhead, at the horizon */
                 f32 nl[4], lp[G3D_LIGHTS][4], ld[G3D_LIGHTS][4], lc[G3D_LIGHTS][4];
                 f32 fbank[G3D_FOG_BANKS][4], fbramp[4];   /* fog banks: x0, z0, x1, z1; the ramp */
                 f32 fogt[4];                            /* the fog's colour at the screen's top, w: where its own begins */
                 f32 lg[4];                              /* the light grid: half its width (m), 1 / a cell, cells a side, lights */
                 f32 hdr[4];                             /* exposure, emissive, bloom, on (the GPU's own say) */
                 f32 amb_up[4], amb_dn[4];               /* the ambient light from overhead and from below (1: as given);
                                                            amb_up.w: how wet the ground is (g3d_wet); amb_dn.w:
                                                            the grain's metres a repeat (g3d_detail; 0 none) */
                 f32 grade[4], haze[4];     /* g3d_grade: contrast, saturation, warmth, 1 on; g3d_haze: per metre,
                                                            most; haze.z: 1 g3d_sheen on */
                 f32 cloud_eye[4], cloud_wind[4];        /* camera in km, quality, wind in m/s, daylight, dusk */
               } GpuParams;
/* the frame's lights by cell of a grid round the eye: lights as 3 float4 each (view space: place, reach; the way
 * it points, cos outer (< -1.5: all round); colour times strength, cos inner); per cell its first index and count */
typedef struct { const f32 *lights; int nlights; const u32 *cells; int ncells; const u32 *idx; int nidx; } GpuLightGrid;
int  gpu_light_grid(const GpuLightGrid *g);          /* this frame's; 0 given: whether the GPU draws one */
typedef struct { const Mesh *mesh; GpuInstance inst; } GpuMeshCmd;
void g3d_light_mask(GpuMeshCmd *c);                  /* which of the frame's lights reach it: into tint.w */
/* A big mesh (ground, a town's quarter) is split on its first draw into parts, one per cell of a grid
 * over it; its GPU copy has the triangles part by part (the Mesh itself keeps its order), and each pass
 * draws only the parts it sees. */
typedef struct { f32 c[3], r; u32 first, count; } MeshPart;   /* sphere in model space; triangles first.. in `order` */
typedef struct { int n, ntris; u32 *order; MeshPart part[]; } MeshParts;   /* order: the triangles, part by part */
const MeshParts *g3d_mesh_parts(const Mesh *m);      /* 0: drawn whole */
void g3d_mesh_ready(Mesh *m);                        /* its bounds and parts made now, not at its first draw (any
                                                        thread, while nothing draws it: a game's builder) */
f32  g3d_inst_scale(const GpuInstance *in);          /* its largest scale */
/* which passes a sphere (model space, radius already scaled) of a drawn instance reaches, of those asked:
 * bit 0 the view, bit 1 + c the sun's cascade c */
int  g3d_sphere_passes(const GpuInstance *in, const f32 *c, f32 r, int want);

/* GPU timing: with tough_gpu_profile on, tough_gpu_ms[i] is how long the GPU took up to mark i from the
 * mark before (smoothed): GPU_SHADOW the sun's view, GPU_SCENE the 3D, GPU_WATER the sea, GPU_GLASS the
 * glass, GPU_2D what is drawn over it, GPU_SHOW resolving and stretching the frame to the window */
enum { GPU_START, GPU_SHADOW, GPU_SCENE, GPU_WATER, GPU_GLASS, GPU_2D, GPU_SHOW, GPU_MARKS };
extern int tough_gpu_profile;
extern f32 tough_gpu_ms[GPU_MARKS];
void gpu_mark(int id);
int  gpu_init(void *window);
void gpu_frame(int w, int h, const GpuParams *p);
void gpu_quads(const GpuQuadVertex *v, int n);
void gpu_clear_depth(void);
void gpu_instances(const GpuInstance *inst, int n);   /* the frame's instances, all passes, in one upload */
void gpu_mesh_draw(Mesh *m, int first, int n);       /* n of them from `first`, one instanced draw */
void gpu_mesh_draw_part(Mesh *m, u32 index0, u32 count, int inst);   /* some of its triangles, one instance */
int  gpu_shadows_ready(void);
void gpu_shadow_begin(int cascade);                  /* draw meshes into the sun's depth map */
void gpu_shadow_end(void);
int  gpu_water_begin(void);                          /* the sea, last: a copy of the frame and its depth to read */
int  gpu_water_shade(void);                          /* after the water's depth alone (if begin gave 2): now its colour */
void gpu_water_end(void);
int  gpu_backdrop(void);                           /* the frame so far, copied smaller and blurred, for gfx_glass */
void gpu_glass_begin(void);                          /* see-through glass, after everything else: blended, no depth written */
void gpu_glass_end(void);
void gpu_mesh_free(void *gpu);
void gpu_mesh_prepare(Mesh *m);                      /* its GPU copy made now, if it has none (g3d: ahead of need) */
void gpu_texture_free(void *tex);                    /* an Image's GPU copy */                       /* a Mesh's GPU copy */
void gpu_screen_image(const u32 *pixels, int w, int h);
int  gpu_image(Image *img, f32 *u0, f32 *v0, f32 *u1, f32 *v1);
void gpu_present(const u32 *cpu_pixels, int w, int h, int client_w, int client_h);   /* cpu_pixels 0: GPU frame */
int  gpu_readback(u32 *dst, int w, int h);
/* OpenGL ES (gpu_gles.c) and its platform: the window is another one, or gone (0; the game's thread says so,
 * between frames; 0 back: it cannot be drawn on); the part of the window the frame is shown in, the rest black */
int  gpu_gles_window(void *window);
void gpu_gles_view(int x, int y, int w, int h);

void g3d_exec_zclear(const Band *b, const void *p);  /* command markers the GPU translator recognizes */
void g3d_exec_gpu_mesh(const Band *b, const void *p);
void g3d_gpu_params(GpuParams *p);
int  g3d_shadow_wants(const GpuMeshCmd *c, int cascade);   /* does it reach into that cascade? */

/* ---------------------------------------------------------------- sound (audio.c)
 * Sounds are made in code: a Sound is mono samples at AUDIO_RATE, built with the synth_* helpers. A voice
 * plays one, once or in a loop; snd_* return a handle (0: none - no device, or no room), and a handle of
 * a voice that has ended is simply ignored. A voice placed in the world (snd_play3d) is heard from the
 * listener (audio_listener, set each frame): full volume within `ref` metres, quieter as 1 / distance
 * beyond, duller far off, panned round the head, its pitch shifted as it comes or goes (Doppler).
 * Mixed on a thread of the platform's (winmm's waveOut on Windows; none yet on Linux). Without a device
 * nothing plays and nothing waits. --wav=file.wav: no device, the mix rendered step by step with the
 * simulation into that file (written when the run ends) - a test; --nosound: silent. */
#define AUDIO_RATE 48000
typedef struct { f32 *s; int n; } Sound;
enum { WAVE_SINE, WAVE_SQUARE, WAVE_SAW, WAVE_TRIANGLE, WAVE_NOISE };
extern f32 audio_volume;                             /* the master volume, 0..1 */
extern int audio_ready;                              /* a sound device is playing */
Sound *sound_new(f32 seconds);                       /* silence, to build on */
void  sound_free(Sound *s);                          /* any voice playing it stops */
void  synth_tone(Sound *s, f32 t0, f32 t1, f32 f0, f32 f1, int wave, f32 amp);   /* add a wave from t0 to t1 s (t1 <= 0: the end),
                                                        gliding from f0 to f1 Hz; WAVE_NOISE ignores the frequency */
void  synth_adsr(Sound *s, f32 attack, f32 decay, f32 sustain, f32 release);   /* seconds; multiplies what is there */
void  synth_decay(Sound *s, f32 t0, f32 tau);        /* from t0 on, e^(-t/tau) */
void  synth_lowpass(Sound *s, f32 freq, f32 q);      /* biquads; q 0.7: plain, higher: a peak at freq */
void  synth_highpass(Sound *s, f32 freq, f32 q);
void  synth_bandpass(Sound *s, f32 freq, f32 q);
void  synth_gain(Sound *s, f32 g);
void  synth_drive(Sound *s, f32 drive);              /* soft clipping: growl, a horn's edge */
void  synth_normalize(Sound *s, f32 peak);
void  synth_echo(Sound *s, f32 delay, f32 feedback);
void  synth_loopable(Sound *s, f32 seconds);         /* the tail faded into the head: a loop without a click */
void  synth_add(Sound *s, const Sound *src, f32 at, f32 vol);
f32   audio_sin(f32 radians);                        /* the maths the helpers use, for a game's own synthesis */
f32   audio_exp(f32 x);
int   snd_play(const Sound *s, f32 vol, f32 pan, f32 pitch, int loop);   /* pan -1 left .. 1 right; pitch 1: as made */
int   snd_play3d(const Sound *s, f32 x, f32 y, f32 z, f32 ref, f32 vol, f32 pitch, int loop);
void  snd_set(int voice, f32 vol, f32 pitch);
void  snd_pan(int voice, f32 pan);
void  snd_move(int voice, f32 x, f32 y, f32 z);      /* a placed voice follows what makes it */
void  snd_stop(int voice, f32 fade_seconds);         /* 0: at once */
int   snd_playing(int voice);
/* A long piece played part by part: when the voice reaches the end of its sound it goes on with `next`,
 * without a gap or a click (one may wait at a time; snd_queued: one still waits). A song's parts are made
 * once and played in any order, a chorus as often as it comes, for the memory of the parts alone. */
void  snd_queue(int voice, const Sound *next);
int   snd_queued(int voice);
void  snd_stop_all(void);
void  audio_listener(f32 x, f32 y, f32 z, f32 fx, f32 fz);   /* where the ears are and which way they face (the ground plane) */
void  audio_init(void);                              /* engine: tough_run calls these */
void  audio_step(void);
void  audio_close(void);
/* the platform's sound out: stereo 16-bit at `rate`; fill(out, frames) makes each block on a thread of
 * the platform's; 0 if there is no device */
int   plat_audio_open(int rate, int frames, void (*fill)(i16 *out, int frames));

/* ---------------------------------------------------------------- the store (store*.c): what the player buys
 * A game that sells nothing calls none of these, and then nothing of a store is in it: the store's code is
 * linked only into a game that calls it, and only then does an Android build add Google Play Billing, its
 * permission and its classes to the package.
 * On Android the shop is Google Play. On a computer there is none (store_ready() is -1) unless the game is
 * started with --store-test: a pretend shop that sells at once, for trying the game's own screens;
 * --store-answer=cancel|wait|fail makes it answer otherwise (wait: paid 5 s later), it keeps what it sold in
 * store-test.txt next to the program, and --store-reset forgets that.
 * The products are made in Play Console, each with an id; the game names them once, at its start, with
 * their kinds. Call these from the game's own thread (init, update, draw). */
enum { STORE_ONCE = 1,                               /* bought once, kept for good: no more ads, a set of levels */
       STORE_USES,                                   /* used up, bought again and again: a bag of coins */
       STORE_SUB };                                  /* a subscription (its base plan) */
typedef struct { const char *id; int kind; } StoreItem;
void store_start(const StoreItem *items, int count); /* at most 64, ids under 64 letters */
int  store_ready(void);                              /* 1 the shop is open, 0 still asking, -1 there is none here */
const char *store_price(const char *id);             /* in the player's money, as the shop writes it ("49,99 TL"),
                                                        UTF-8; 0 until the shop has said */
int  store_buy(const char *id);                      /* shows the shop's sheet; 0 when it cannot now (not open, price
                                                        not known yet, another purchase going on, already owned) */
enum { STORE_BOUGHT = 1, STORE_CANCELLED, STORE_WAITING, STORE_FAILED };
int  store_result(void);                             /* how the last purchase ended, said once; 0: nothing new.
                                                        STORE_WAITING: to be paid later (cash at a shop): it comes in
                                                        by itself once paid, even days later */
int  store_owned(const char *id);                    /* STORE_ONCE, STORE_SUB: 1 while the player has it (remembered
                                                        for a phone with no connection) */
/* STORE_USES: how many were bought and not handed out yet. A purchase may come in at any time (a later payment,
 * one made while the game was away), so ask now and then. From this call on they count as handed out: give
 * them and save the game at once. */
int  store_take(const char *id);

/* ---------------------------------------------------------------- ads (ads*.c): what pays for a free game
 * A game that shows no ads calls none of these, and then nothing of ads is in it: the ads' code is linked only
 * into a game that calls it, and only then does an Android build add Google's ads library (AdMob), its consent
 * form, their permissions and their classes to the package (that build needs --admob-id: the app's id in AdMob).
 * Before the first ad the player is asked what the law where they live wants asked (in Europe: consent, with
 * Google's form, made in AdMob under Privacy & messaging). ads_start does all of it by itself - the form, then
 * the ads library, then one ad of each kind kept loaded, the next loaded as one is shown - and the game only
 * asks whether one is ready. On a computer there are no ads (ads_state() is -1) unless the game is started
 * with --ads-test: pretend ones, nothing drawn, for trying the game's own flow (a full screen ad "shows" for
 * 2 seconds and a reward is earned; --ads-answer=close|fail|none: closed early, not shown, never ready).
 * The units are made in AdMob, each with an id; while the game is being made, use Google's test units
 * (docs/ads.md). Call these from the game's own thread (init, update, draw). */
enum { ADS_FULL = 1,                                 /* a full screen at a pause: between two levels (an interstitial) */
       ADS_REWARD,                                   /* a full screen the player chooses to watch, for a reward */
       ADS_BANNER };                                 /* a strip along an edge of the screen */
typedef struct { int kind; const char *unit; } AdsUnit;   /* the unit's id in AdMob: "ca-app-pub-.../..." */
/* One unit for each kind the game uses. options: words with spaces between, or 0:
 *   children          every ad as for a child (a game children play too: Google Play's Families rules)
 *   rating=G          the oldest audience an ad may be made for: G, PG, T or MA
 *   test-device=ID    this phone gets test ads, also from real units (its id is in the phone's log)
 *   test-europe       a test device counts as being in Europe: the consent form shows wherever the phone is */
void ads_start(const AdsUnit *units, int count, const char *options);
int  ads_state(void);                                /* 1 ads may be shown; 0 not yet (the player is being asked, or
                                                        cannot be reached now); -1 there are none here */
int  ads_ready(int kind);                            /* one is loaded: ads_show would show it now (ADS_BANNER: it is
                                                        on the screen) */
int  ads_show(int kind);                             /* ADS_FULL, ADS_REWARD: over the game, which the system holds
                                                        until the ad is closed; 0 when none is ready */
int  ads_showing(void);                              /* 1 from ads_show until that ad is gone */
enum { ADS_CLOSED = 1, ADS_REWARDED, ADS_FAILED };
int  ads_result(void);                               /* how the ad shown last ended, said once; 0: nothing new.
                                                        ADS_REWARDED: watched to its end: give the reward.
                                                        ADS_CLOSED: an ADS_FULL ended, or an ADS_REWARD was closed
                                                        early. ADS_FAILED: it could not be shown */
enum { ADS_BOTTOM = 1, ADS_TOP };
void ads_banner(int where);                          /* the strip: ADS_BOTTOM, ADS_TOP; 0 takes it away */
int  ads_banner_height(void);                        /* framebuffer pixels it covers from that edge now (0: it is not
                                                        there): keep the game's buttons out of them */
int  ads_privacy(void);                              /* 1: the player has choices they may change (Europe): the game
                                                        must offer a button for it, in its settings */
void ads_privacy_show(void);                         /* that button: Google's form again */

/* ---------------------------------------------------------------- the network (net*.c): a small HTTPS POST
 * For a game that sends something to its own server now and then: anonymous play counts in a small JSON batch,
 * say. A game that sends nothing calls none of these, and then nothing of it is in it: the code is linked only
 * into a game that calls net_post, and only then does an Android build ask for the INTERNET permission.
 * A send is an HTTPS POST made in the background by the system's own HTTPS (Android's java.net, Windows' WinHTTP,
 * macOS' NSURLSession: their certificates, the machine's proxy), one after another: no cookies, a redirect is not
 * followed (its 3xx is the answer), about 15 seconds of silence and it gives up, and 30 seconds after net_post it
 * counts as failed whatever happens. The answer's body is not kept. A send under way goes on while the game is put
 * aside. Linux has none: net_post is 0 there. Call these from the game's own thread (init, update, draw). */
int net_post(const char *url, const char *content_type, const void *body, int len);
    /* starts a POST of len bytes (at most 1 MB; content_type 0: application/octet-stream) to an https:// address;
       its id (> 0), or 0 when it cannot: no network here, not an https:// address, 8 sends already under way */
int net_result(int id);
/* Android HTTPS GET for small settings. Other systems return 0 at start.
 * No redirects. Poll with the matching id: 0 pending, -1 failure, else
 * HTTP status. Only 200 copies data, up to 128 bytes, no terminator.
 * A larger reply or insufficient capacity fails without a partial copy.
 * The queue is shared with POST. GET expires after ten seconds. */
int net_get(const char *url);
int net_get_result(int id, void *body, int cap, int *len);
    /* 0 still going; the HTTP status when done (200..599); -1 it failed (no network, the name not found, TLS, no
       answer in time) or the id is not known. Said once: after an answer that is not 0 the id is forgotten */

/* ---------------------------------------------------------------- the local network (lan_*.c): UDP between devices
 * For games played by phones on the same Wi-Fi (or computers on the same network), with no server: one socket,
 * small datagrams (up to about 1400 bytes each, so nothing is split on the way), sent to one address or to the
 * whole network at once (LAN_BROADCAST). Nothing is waited for: lan_recv is asked from update() until it has
 * nothing more. Datagrams may be lost, doubled or come out of order: a game sends its state again and again
 * rather than counting on one packet. A game that calls none of these has none of it: the code is linked only
 * into a game that calls lan_open, and only then does an Android build ask for the INTERNET, ACCESS_WIFI_STATE
 * and CHANGE_WIFI_MULTICAST_STATE permissions (the last for a Wi-Fi multicast lock, held while the socket is
 * open: many phones drop broadcasts to save power without one). Addresses are IPv4 in host order
 * (192.168.1.20 is 0xC0A80114). Call these from the game's own thread (init, update, draw). */
#define LAN_BROADCAST 0xFFFFFFFFu                    /* every device on the network */
#define LAN_LOOPBACK  0x7F000001u                    /* this machine (127.0.0.1): copies of a game on one computer */
#define LAN_PORTS     12                             /* lan_open tries port .. port + 11 */
#define LAN_MAX       1472                           /* the most a datagram carries without being split (Ethernet) */
#define LAN_NETWORKS  8                              /* lan_addresses gives at most this many */
int  lan_open(int port);                             /* a socket on every address of this device at port, or the next free
                                                        one of the LAN_PORTS from it (several copies on one computer); the
                                                        port it got, 0 when none (no network here, all taken). Broadcasts
                                                        allowed. Again while open: the port it already has */
int  lan_send(u32 addr, int port, const void *data, int len);   /* len bytes (1..LAN_MAX) as one datagram: 1 sent, 0 not.
                                                        To LAN_BROADCAST it goes to 255.255.255.255 and to the broadcast
                                                        address of each network of lan_addresses as well (a phone that is
                                                        a hotspot, a computer with a VPN: 255.255.255.255 alone would
                                                        leave by the wrong way); 1 when any of them went */
int  lan_addresses(u32 *addr, u32 *mask, int max);  /* this device's IPv4 addresses and their netmasks (Wi-Fi, hotspot,
                                                        Ethernet, mobile; not loopback), at most max (LAN_NETWORKS is
                                                        plenty): how many. Shown to players so one can type another's
                                                        address when broadcasts are not let through. 0: none, no network */
int  lan_recv(void *buf, int cap, u32 *addr, int *port);         /* the next datagram waiting: its size (cut to cap), who
                                                        sent it (addr, port may be 0); 0 nothing waiting; -1 no socket */
void lan_close(void);

/* ---------------------------------------------------------------- Play Games (cloud*.c): saves in the cloud, achievements
 * The player's progress kept on their Google account (Google Play Games' Saved Games, on their own Google Drive),
 * so it comes back on a new phone or after the game was deleted; and achievements, which Play Games shows (in its
 * Sidekick over the game too). A game that calls none of these has nothing of it in it: the code is linked only
 * into a game that calls them, and only then does an Android build add Play Games Services, its permissions and
 * our class that talks to it (that build needs --games-id: the game's project id in Play Console).
 * cloud_start starts Play Games, which signs the player in by itself where it can. On a computer there is none
 * (cloud_ready() is -1) unless the game is started with --cloud-test: a pretend cloud in cloud-test.dat next to
 * the program, signed in a moment after the start (--cloud-answer=out: signed out until cloud_sign_in;
 * =fail: every read and write fails; --cloud-reset forgets the saves). One read or write at a time; a conflict
 * between two phones is settled by keeping the save written last. Call these from the game's own thread. */
void cloud_start(void);                              /* at the start: Play Games signs the player in by itself, if it can */
int  cloud_ready(void);                              /* 1 signed in: saves can be read and written; 0 still asking;
                                                        -1 none here (a computer, no Play Games, not signed in) */
void cloud_sign_in(void);                            /* for a button: Play Games' own sign-in, for a player not signed in */
int  cloud_read(const char *name);                   /* starts reading the save called name; 0 when it cannot now (not
                                                        signed in, another read or write going on, a name that is not
                                                        1..100 of a-z A-Z 0-9 - . _ ~) */
int  cloud_write(const char *name, const void *data, int len);   /* starts replacing it (at most 1 MB); 0 when it cannot now */
enum { CLOUD_EMPTY = -1, CLOUD_WRITTEN = -2, CLOUD_FAILED = -3 };
int  cloud_result(void *data, int cap);              /* how the last read or write ended, said once: 0 still going or
                                                        nothing new; > 0 a read's size, its bytes copied into data (no
                                                        more than cap of them); CLOUD_EMPTY no such save yet (or it is
                                                        empty); CLOUD_WRITTEN; CLOUD_FAILED (no network, not signed in, ...) */
/* Achievements, made in Play Console with their ids ("CgkI..."); Play Games keeps them, also when sent offline.
 * They need the player signed in (cloud_start first); without that they are dropped. */
void achievement_unlock(const char *id);
void achievement_add(const char *id, int steps);    /* an incremental one: steps more */
void achievement_list(void);                         /* Play Games' own screen of the game's achievements */

/* ---------------------------------------------------------------- core (core.c) */
extern int tough_fps;
extern i64 tough_ticks;                              /* update steps since start */
#define TOUGH_PRIVATE_FRAME 1
extern int tough_private_frame;                     /* Set on draw: 1 skips this frame for --lastframe, including on exit. Default 0. */
extern int tough_shot;                               /* --shot: deterministic run, saves tough_shot.bmp */
extern int tough_esc_quits;                          /* 1 (default): Esc ends the run; 0: the game takes Esc (a pause menu) */
extern int tough_gpu_key;                            /* 1 (default): G switches GPU / CPU; 0: the game takes G */
extern int tough_paused;                             /* 1: the world holds still - update() still runs (for a menu), tough_ticks
                                                        stays, frames are drawn at the last step (tough_alpha = FX) */
void tough_quit(void);                               /* end the run after this frame */
/* The intro (intro.c): under five seconds, drawn in code, before the game's init - MADE WITH TOUGH. Set these before
 * tough_run. Its sound is the game's choice. A --shot run has no intro, so its steps are the game's own. */
extern int tough_intro_tap;                          /* 0 (default) or 1 to ease into the final logo on a fresh tap */
extern int tough_intro_sound;                        /* 1 (default): the intro has its sound; 0: it plays silent */
extern int tough_intro;                              /* 1 (default); 0: no intro - for tools (the launcher), not games */
void intro_start(void);                              /* engine: tough_run calls these */
int  intro_update(void);                             /* 0 once it is over */
void intro_draw(void);
extern int tough_fps_limit;                          /* 0 = draw as fast as possible (default) */
extern i64 tough_alpha;                              /* FX: where this frame sits between the last two updates */
extern i64 tough_draw_us, tough_present_us;          /* averaged cost of the last frames, microseconds */
extern int tough_pixel_scale;                        /* screen pixels per framebuffer pixel (default 1) */
extern int tough_render_scale;                       /* percent of those pixels drawn, 25..100 (default 100); below 100 the GPU
                                                        stretches the frame smoothly to the window */
extern int tough_vsync;                              /* 1: each frame waits for the screen's refresh (GPU) */
void tough_set_fullscreen(int on);                   /* as F11 does */
int  tough_fullscreen(void);
/* Work in the background: fn runs on a thread of its own while the main loop goes on - update() and
 * draw() keep being called, so the game can show a loading screen. tough_background_done() is 1 once fn
 * has returned (and when nothing was started). fn must not draw; tough_parallel works from it. */
void tough_background(void (*fn)(void));
int  tough_background_done(void);

void tough_set_fps_limit(int fps);                   /* 0 = unlimited; also --fps=N on the command line */
/* Renderer: the GPU when there is one (Windows: Direct3D 11), otherwise every CPU core. Key G switches
 * at run time; --cpu starts on the CPU renderer, --gdi does not use the GPU at all. */

/* The framebuffer follows the window: gfx_w = window width / scale, so read gfx_w and gfx_h every frame.
 * scale 0 keeps the size given to tough_run and stretches it; -1 picks the scale that makes the first
 * frame the size given to tough_run (pixel-art games). Also --scale=N; key + renders sharper, - faster.
 * F11 toggles full screen. */
void tough_set_pixel_scale(int scale);
/* FPS, draw and present time, resolution, cores; returns the y below it */
int  tough_draw_stats(int x, int y, int scale);

/* blend previous and current update state for smooth drawing at any frame rate */
static inline i64 lerp_fx(i64 prev, i64 cur, i64 t) { return prev + ((cur - prev) * t >> 16); }
#define TOUGH_LERP(prev, cur) lerp_fx((prev), (cur), tough_alpha)

typedef void (*tough_fn)(void);
int tough_run(const char *title, int w, int h, tough_fn init, tough_fn update, tough_fn draw);

/* the game defines this */
int tough_main(void);

#endif
