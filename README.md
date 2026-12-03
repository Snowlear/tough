# Tough

A 2D/3D game engine written from scratch, as close to the machine as practical.

**The rule: nothing ready-made.** No C standard library (libc), no third-party libraries. Memory
routines, math, the sine table, the font, the thread pool, 2D drawing and the 3D rasterizer are all
written here. The only code that talks to the operating system is in `engine/platform_*.c`: it opens a
window, reads input, starts threads and copies finished pixels to the screen.

Today everything is drawn on the CPU, on every core, 8 pixels at a time. A GPU back end is next: it will
use the operating system's own door to the graphics card (Direct3D, Vulkan, Metal) only to run our own
shaders, and the CPU renderer stays as the fallback for machines without one.

| `examples/city.c` — 4096 buildings | `examples/sprites.c` — thousands of sprites |
|---|---|
| ![city](docs/city.png) | ![sprites](docs/sprites.png) |
| **`examples/bounce3d.c`** | **`examples/bounce.c`** |
| ![3D](docs/bounce3d.png) | ![2D](docs/bounce.png) |

## Platforms

| Target | Display | Input | Threads | Status |
|---|---|---|---|---|
| Windows x64 / ARM64 | Win32 window + GDI blit from a DIB section | window messages | `CreateThread`, `WaitOnAddress` | ✅ builds, x64 tested |
| Linux x64 | `/dev/fb0` via raw system calls | `/dev/input/event*` | raw `clone` + `futex` | ✅ builds, not yet tested |
| Raspberry Pi (Linux ARM64) | `/dev/fb0`, 16 or 32 bit | `/dev/input/event*` | raw `clone` + `futex` | ✅ builds, not yet tested |
| macOS, Android | — | — | — | planned |

The Linux build needs no X11 or Wayland. It runs from a plain text console and switches the console to
graphics mode itself. It needs read access to `/dev/fb0` and `/dev/input` (the `video` and `input`
groups, or `sudo`).

## Building

The C compiler inside [Zig](https://ziglang.org) is used, and nothing else from Zig
(`-nostdlib -ffreestanding`). It cross-compiles to every target from one machine:

```powershell
winget install zig.zig
```

```powershell
.\build.ps1 examples\city.c -Run
```

```powershell
.\build.ps1 examples\city.c -Target linux-arm64
```

```powershell
.\build.ps1 -All
```

Output goes to `build\<target>\`. x86-64 builds target AVX2 CPUs (2013 and later) by default; add
`-Cpu baseline` for older ones. ARM64 builds use NEON, which every 64-bit ARM CPU has.

## Examples

| Example | What it shows | Keys |
|---|---|---|
| `city.c` | Procedural city of 4096 buildings, free flight, frustum culling, distance fog, near-plane clipping | WASD fly, arrows look, Q/E down/up, Shift fast, P autopilot |
| `sprites.c` | Fast-scrolling parallax layers and up to 50 000 alpha-blended sprites | up/down sprite count, left/right scroll speed |
| `bounce3d.c` | Bouncing beach ball: squash, roll, shadow | arrows orbit, Space kick, R reset |
| `bounce.c` | 2D balls with collisions, pixel-art scaling | click new ball, Space jump, R reset |

Keys every example has: **F** toggles the 60 FPS limit, **+ / -** render resolution, **F11** full screen,
**Esc** quit. The window can be resized or maximized.

Command line: `--window=1920x1080` window size, `--scale=N` screen pixels per rendered pixel,
`--threads=N` number of drawing threads, `--fps=N` frame limit. `--shot` plays 150 simulation steps,
saves `tough_shot.bmp` and exits (also works on Linux without a display); `--shot --live` does it in real
time, so the numbers in the image are real. `python tools\bmp2png.py tough_shot.bmp shot.png` converts it.

## Performance

Windows x64, 12-thread desktop CPU with AVX2, 1920x1080, unlimited frame rate:

| Example | 1 core | all cores |
|---|---|---|
| `city.c` (~1800 meshes visible, ~6000 triangles) | 53 FPS | **171 FPS** |
| `sprites.c` (2000 alpha-blended sprites + parallax) | 252 FPS | **439 FPS** |
| `bounce3d.c` | 285 FPS | **414 FPS** |

At 1920x1080, copying the finished frame to the screen through GDI costs about 1 ms of every frame,
and memory bandwidth caps how much more cores help at high resolutions. Both are what the GPU back end
removes.

## How drawing works

* `draw()` only **records** commands (`gfx_*`, `g3d_draw`). `g3d_draw` culls the mesh with its bounding
  sphere, transforms it, clips triangles against the near plane and sets up each triangle once.
* At the end of the frame the screen is split into **bands of 8 rows**. Commands are sorted into the
  bands they touch, and every core takes bands from a shared counter and runs their commands in the
  recorded order. No two threads ever write the same pixel, and the result is identical to drawing
  one command after another.
* The triangle rasterizer and the sprite blender work on **8 pixels per step** with the compiler's own
  vector types (SSE/AVX2 on x86-64, NEON on ARM64): no intrinsics headers, no libraries.
* Game logic runs at a fixed **60 Hz**; each frame is drawn at the real moment between the last two
  steps (`tough_alpha`, `TOUGH_LERP(previous, current)`), so every frame above 60 is a smoother one.
  The frame rate is unlimited by default; `tough_set_fps_limit(60)`, `--fps=60` or **F** cap it.
* The framebuffer follows the window: `gfx_w` and `gfx_h` are the current size, read them every frame.
  By default the engine renders at the window's native resolution (`tough_set_pixel_scale(1)`).
  Pixel-art games call `tough_set_pixel_scale(-1)` to keep their original size and scale it up.

## Engine API

```c
#include "tough.h"

static Mesh *ball;
static i64 y, prev_y, vy;
static void init(void)   { g3d_init(); ball = mesh_sphere(14, 20, 0xFFFFFF, 0xE94F37); }
static void update(void) {                     /* fixed 60 Hz */
    prev_y = y;                                /* keep the previous step for drawing */
    if (key_hit(KEY_SPACE)) vy = 8000;
    /* ... */
}
static void draw(void) {                       /* as often as possible */
    gfx_vgradient(0, gfx_h, 0x202040, 0x6070A0);   /* 2D: gfx_rect, gfx_sprite, gfx_ball, gfx_text ... */
    g3d_begin();                               /* 3D: clear the depth buffer */
    g3d_fog(0x6070A0, 50 * FX, 200 * FX);      /* optional; nothing beyond 200 units is drawn */
    g3d_camera(0, 0, 0, yaw, pitch, 10 * FX);  /* orbit camera; g3d_camera_free for a free one */
    g3d_draw(ball, 0, TOUGH_LERP(prev_y, y), 0, FX, FX, FX, 0, 0);
    tough_draw_stats(10, 10, 2);               /* FPS, draw and present time, resolution, cores */
}
int tough_main(void) { return tough_run("My game", 640, 360, init, update, draw); }
```

3D values are 16.16 fixed point (`FX` = 1.0). Angles are 1024 units per full turn (`fsin`, `fcos`);
the free camera takes fine angles, 1024 × 256 per turn, so slow turns stay smooth. Meshes:
`mesh_sphere`, `mesh_floor`, `mesh_box`, or build your own with `mesh_vertex` and `mesh_tri`.
`tough_parallel(fn, ctx, count)` runs your own work on every core. The whole API is in
[engine/tough.h](engine/tough.h).

## Layout

```
engine/tough.h            the whole API
engine/base.c             memset/memcpy, strings, isqrt, random numbers (replaces libc)
engine/core.c             main loop, thread pool, input, window size, frame limiter, stats overlay
engine/gfx.c              command queue, band scheduler, 2D drawing, sprites, 3x5 font, BMP export
engine/g3d.c              3D: culling, transforms, clipping, fog, SIMD z-buffer rasterizer, meshes
engine/platform_win32.c   Windows
engine/platform_linux.c   Linux / Raspberry Pi: system calls and thread start in x86-64 and ARM64 assembly
examples/                 city.c, sprites.c, bounce3d.c, bounce.c
tools/                    bmp2png.py (screenshot converter), crop_stack.py (compare screenshots)
lang/                     The Tough language: its own compiler (x86-64 machine code + PE writer) and the
                          first version of the engine written in it. See lang/build.ps1,
                          lang/tests/run_tests.py
```

## Roadmap

* GPU back end through the operating system's GPU interface, with our own shaders; CPU renderer as fallback
* Transform and cull meshes on every core too (today that part runs on the main thread)
* Try the Linux and Raspberry Pi builds on real hardware
* macOS (Cocoa through library-free Objective-C calls) and Android (NativeActivity)
* Texture mapping, level of detail, occlusion culling for big scenes
* Audio: our own mixer, with only a sound buffer from the platform layer
* A C back end for the Tough language: write game logic in Tough and run it on every platform

## License

[MIT](LICENSE): you can use, modify, distribute and sell Tough and the games you make with it, closed
source included. The only condition is keeping the license text with the code.
