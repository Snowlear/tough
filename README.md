# Tough

A 2D/3D game engine written from scratch, as close to the machine as practical.

**The rule: nothing ready-made.** No C standard library (libc), no OpenGL/Vulkan/Metal/DirectX, no
third-party libraries. Memory routines, math, the sine table, the font, 2D drawing and the 3D rasterizer
are all written here. The only code that talks to the operating system is in `engine/platform_*.c`,
and it only opens a window, reads input and copies finished pixels to the screen.

| 2D: `examples/bounce.c` | 3D: `examples/bounce3d.c` |
|---|---|
| ![2D](docs/bounce.png) | ![3D](docs/bounce3d.png) |

## Platforms

| Target | Display | Input | Status |
|---|---|---|---|
| Windows x64 / ARM64 | Win32 window + GDI blit | window messages | ✅ builds, x64 tested |
| Linux x64 | `/dev/fb0` via raw system calls | `/dev/input/event*` | ✅ builds, not yet tested |
| Raspberry Pi (Linux ARM64) | `/dev/fb0`, 16 or 32 bit | `/dev/input/event*` | ✅ builds, not yet tested |
| macOS, Android | — | — | planned |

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
.\build.ps1 examples\bounce3d.c -Run
```

```powershell
.\build.ps1 examples\bounce3d.c -Target linux-arm64
```

```powershell
.\build.ps1 -All
```

Output goes to `build\<target>\`. Executables are 15–25 KB.

* **3D demo:** arrows orbit the camera, Space kicks the ball, F toggles the 60 FPS limit, R resets, Esc quits.
* **2D demo:** click throws a new ball, Space makes every ball jump, F toggles the 60 FPS limit, R resets,
  Esc quits.
* `--shot` plays 150 simulation steps, saves `tough_shot.bmp` and exits; it also works on Linux without a
  display. `--shot --live` does the same in real time, so the FPS shown in the image is real.
  To convert it: `python tools\bmp2png.py tough_shot.bmp shot.png`

## Frame rate

By default **the frame rate is unlimited**: the engine draws as many frames as the hardware allows
(640x360 3D demo on Windows x64: ~345 FPS; drawing alone runs at ~1900 FPS, the rest is the copy to the
screen).

* Game logic runs at a fixed **60 Hz** step so it behaves the same on every machine.
* Each frame is drawn at the real moment between the last two steps (`tough_alpha`,
  `TOUGH_LERP(previous, current)`), so every frame above 60 is a genuinely smoother one.
* A limit is optional: `tough_set_fps_limit(60)` in code (0 = unlimited), `--fps=60` on the command line,
  or **F** in the demos.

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
    gfx_clear(0x202040);                       /* 2D: gfx_rect, gfx_circle, gfx_ball, gfx_shadow, gfx_text */
    g3d_begin();                               /* 3D: clear the depth buffer */
    g3d_camera(0, 0, 0, yaw, pitch, 10 * FX);  /* orbit camera */
    g3d_draw(ball, 0, TOUGH_LERP(prev_y, y), 0, FX, FX, FX, 0, 0);
}
int tough_main(void) { return tough_run("My game", 640, 360, init, update, draw); }
```

3D values are 16.16 fixed point (`FX` = 1.0). Angles are 1024 units per full turn (`fsin`, `fcos`).
The whole API is in [engine/tough.h](engine/tough.h).

## Layout

```
engine/tough.h            the whole API
engine/base.c             memset/memcpy, strings, isqrt, random numbers (replaces libc)
engine/core.c             main loop, input state, frame limiter
engine/gfx.c              2D drawing, 3x5 font, BMP export
engine/g3d.c              3D: sine table, camera, z-buffer triangle rasterizer, Gouraud lighting, meshes
engine/platform_win32.c   Windows
engine/platform_linux.c   Linux / Raspberry Pi: system calls (x86-64 and ARM64 assembly), fb0, evdev
examples/                 bounce.c, bounce3d.c
tools/bmp2png.py          screenshot converter
lang/                     The Tough language: its own compiler (x86-64 machine code + PE writer) and the
                          first version of the engine written in it. See lang/build.ps1,
                          lang/tests/run_tests.py
```

## Roadmap

* Try the Linux and Raspberry Pi builds on real hardware
* macOS (Cocoa through library-free Objective-C calls) and Android (NativeActivity)
* Rasterizer: near-plane clipping, texture mapping, multi-core drawing
* Audio: our own mixer, with only a sound buffer from the platform layer
* A C back end for the Tough language: write game logic in Tough and run it on every platform

## License

[MIT](LICENSE): you can use, modify, distribute and sell Tough and the games you make with it, closed
source included. The only condition is keeping the license text with the code.
