/*
 * Tough engine - public API.
 *
 * Freestanding C: no C standard library, no graphics API. Everything the engine
 * needs (memory, math, text, 2D and 3D rendering) is implemented in engine/.
 * The only code that talks to the operating system lives in engine/platform_*.c.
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

#define TOUGH_STEP_US 16667          /* fixed simulation step: 60 updates per second */
#define FX 65536                     /* 16.16 fixed point: FX == 1.0 */
#define FP 256                       /* 24.8 fixed point used by 2D games */

/* ---------------------------------------------------------------- keys */
enum {
    KEY_NONE, KEY_ESC, KEY_SPACE, KEY_ENTER, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN,
    KEY_SHIFT, KEY_CTRL, KEY_TAB, KEY_BACKSPACE,
    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
    KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,
    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
    KEY_COUNT
};

/* ---------------------------------------------------------------- platform (platform_*.c) */
int   plat_init(const char *title, int w, int h);   /* window / display for a w*h framebuffer */
int   plat_pump(void);                               /* process OS events; 0 = quit requested */
void  plat_present(const u32 *pixels);               /* show a w*h 0xRRGGBB framebuffer */
i64   plat_now_us(void);
void  plat_sleep_ms(int ms);
void *plat_alloc(usize size);                        /* zeroed memory */
int   plat_write_file(const char *path, const void *data, usize size);
int   plat_has_arg(const char *flag);
const char *plat_arg(const char *prefix);           /* text after "--name=" on the command line, or 0 */
void  plat_exit(int code);

int  key_down(int key);
int  key_hit(int key);                               /* went down since the last update step */
int  mouse_x(void);                                  /* framebuffer coordinates */
int  mouse_y(void);
int  mouse_down(void);
int  mouse_hit(void);
void input_clear_hits(void);

/* used by platform layers to feed input */
void input_key(int key, int down);
void input_mouse_move(int x, int y);
void input_mouse_button(int down);

/* ---------------------------------------------------------------- base (base.c) */
void *mem_set(void *dst, int value, usize n);
void *mem_copy(void *dst, const void *src, usize n);
void  mem_fill32(u32 *dst, u32 value, usize count);
usize str_len(const char *s);
int   str_find(const char *hay, const char *needle);
const char *str_int(i64 v);                          /* static buffer */
i64   str_to_int(const char *s);                     /* leading decimal number, 0 if none */

static inline i64 abs64(i64 a) { return a < 0 ? -a : a; }
static inline i64 min64(i64 a, i64 b) { return a < b ? a : b; }
static inline i64 max64(i64 a, i64 b) { return a > b ? a : b; }
static inline i64 clamp64(i64 v, i64 lo, i64 hi) { return v < lo ? lo : v > hi ? hi : v; }
i64  isqrt(i64 n);
void rand_seed(u64 s);
u64  rand_u64(void);
i64  rand_range(i64 lo, i64 hi);                     /* inclusive */

/* ---------------------------------------------------------------- 2D (gfx.c) */
extern u32 *gfx_fb;
extern int gfx_w, gfx_h;

void gfx_init(int w, int h);
u32  rgb(i64 r, i64 g, i64 b);
u32  gfx_lerp_color(u32 a, u32 b, i64 t, i64 tmax);
void gfx_clear(u32 color);
void gfx_pixel(int x, int y, u32 color);
void gfx_hline(int x0, int x1, int y, u32 color);
void gfx_rect(int x, int y, int w, int h, u32 color);
void gfx_vgradient(int y0, int y1, u32 top, u32 bottom);
void gfx_circle(int cx, int cy, int r, u32 color);
void gfx_shadow(int cx, int cy, int rx, int ry, int alpha);   /* darken an ellipse, alpha 0..256 */
void gfx_ball(int cx, int cy, int r, u32 color);               /* lit sphere */
int  gfx_text(int x, int y, const char *s, int scale, u32 color);
int  gfx_text_shadow(int x, int y, const char *s, int scale, u32 color);
int  gfx_text_width(const char *s, int scale);
int  gfx_save_bmp(const char *path);

/* ---------------------------------------------------------------- 3D (g3d.c) */
/* lengths in FX units, angles: 1024 per full turn */
i64 fsin(i64 a);
i64 fcos(i64 a);
static inline i64 fmul(i64 a, i64 b) { return (a * b) >> 16; }

typedef struct { i64 x, y, z, nx, ny, nz; } Vertex;
typedef struct { i32 a, b, c; u32 color; } Tri;
typedef struct { int nverts, ntris; Vertex *verts; Tri *tris; } Mesh;

extern i64 g3d_focal;
extern int g3d_tris;                                 /* triangles drawn this frame */
extern i64 g3d_px, g3d_py, g3d_pz, g3d_vz;           /* last g3d_project() result */

void  g3d_init(void);
void  g3d_light(i64 x, i64 y, i64 z);
void  g3d_begin(void);                               /* clear the depth buffer */
void  g3d_camera(i64 tx, i64 ty, i64 tz, i64 yaw, i64 pitch, i64 dist);
int   g3d_project(i64 x, i64 y, i64 z);
void  g3d_draw(const Mesh *m, i64 px, i64 py, i64 pz, i64 sx, i64 sy, i64 sz, i64 rx, i64 ry);
Mesh *mesh_new(int maxv, int maxt);
int   mesh_vertex(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz);
void  mesh_tri(Mesh *m, int a, int b, int c, u32 color);
Mesh *mesh_sphere(int stacks, int slices, u32 c1, u32 c2);
Mesh *mesh_floor(int n, i64 size, u32 c1, u32 c2);

/* ---------------------------------------------------------------- core (core.c) */
extern int tough_fps;
extern i64 tough_ticks;                              /* update steps since start */
extern int tough_shot;                               /* --shot: deterministic run, saves tough_shot.bmp */
extern int tough_fps_limit;                          /* 0 = draw as fast as possible (default) */
extern i64 tough_alpha;                              /* FX: where this frame sits between the last two updates */

void tough_set_fps_limit(int fps);                   /* 0 = unlimited; also --fps=N on the command line */

/* blend previous and current update state for smooth drawing at any frame rate */
static inline i64 lerp_fx(i64 prev, i64 cur, i64 t) { return prev + ((cur - prev) * t >> 16); }
#define TOUGH_LERP(prev, cur) lerp_fx((prev), (cur), tough_alpha)

typedef void (*tough_fn)(void);
int tough_run(const char *title, int w, int h, tough_fn init, tough_fn update, tough_fn draw);

/* the game defines this */
int tough_main(void);

#endif
