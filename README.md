# Tough

A 2D/3D game engine written from scratch, as close to the machine as practical.

**The rule: nothing ready-made.** No C standard library (libc), no third-party libraries, no SDK
headers. Memory routines, math, the sine table, the font, the thread pool, 2D drawing, the 3D rasterizer
and the shaders are all written here. The only code that talks to the operating system is in
`engine/platform_*.c` and `engine/gpu_*.c`.

**Two renderers, one engine.** When there is a graphics card, the engine draws on it, through the door
the operating system itself provides (Direct3D 11 on Windows, Metal on macOS, used only to run our own
shaders). Without
one, every CPU core draws, 8 pixels at a time. Games don't change between the two: both execute the same
command queue, and **G** switches between them while the game runs.

| `examples/city.c` — 4096 buildings | `examples/sprites.c` — thousands of sprites |
|---|---|
| ![city](docs/city.png) | ![sprites](docs/sprites.png) |
| **`examples/bounce3d.c`** | **`examples/bounce.c`** |
| ![3D](docs/bounce3d.png) | ![2D](docs/bounce.png) |

## Platforms

| Target | Renderer | Display | Input | Threads | Status |
|---|---|---|---|---|---|
| Windows x64 / ARM64 | **GPU (Direct3D 11)**, CPU fallback | DXGI flip swap chain, GDI without a GPU | window messages | `CreateThread`, `WaitOnAddress` | ✅ builds, x64 tested |
| Linux x64 | CPU | `/dev/fb0` via raw system calls | `/dev/input/event*` | raw `clone` + `futex` | ✅ builds, not yet tested |
| Raspberry Pi (Linux ARM64) | CPU | `/dev/fb0`, 16 or 32 bit | `/dev/input/event*` | raw `clone` + `futex` | ✅ builds, not yet tested |
| macOS (Apple silicon / Intel) | **GPU (Metal)**, CPU fallback | `CAMetalLayer`, Core Graphics without a GPU | AppKit events | `pthread`, `os_sync_wait_on_address` | ✅ builds, Apple silicon tested (Intel build under Rosetta) |
| Android 8.0+, phones, tablets, Google TV (ARM64 / x86-64) | CPU | the window's own buffer (`ANativeWindow`) | fingers (multi-touch), keys, a remote, a gamepad | bionic `pthread`, `futex` | ✅ builds an APK and a Google Play bundle; ARM64 tested on the Android 16 emulator, not yet on a real phone |

`d3d11.dll` and `d3dcompiler_47.dll` ship with Windows; they are loaded at run time, and if either is
missing or the card is older than Direct3D 10 class, the engine quietly uses the CPU renderer.

On macOS the program links only `libSystem` (the system's own interface, as `kernel32` is on Windows).
AppKit, Metal, QuartzCore and AudioToolbox come with every Mac and are loaded at run time; Objective-C is
called through `objc_msgSend` by hand, the way the D3D11 back end calls COM tables, and the shaders are
our own Metal source, compiled by the system when the game starts. Without Metal (or with `--gdi`) the
CPU's frames are shown through Core Graphics. A game's `C:\Windows\Fonts\...` paths work on the Mac too:
the same faces from `/System/Library/Fonts/Supplemental`, Segoe UI as San Francisco, Consolas as SF Mono.

On Android the game is a library the system's own `NativeActivity` loads: no SDK headers, and no Java of ours
but one empty class under that activity (`org.tough.ToughActivity`), there only so Google Play's automatic
protection has code to put its checks in.
It links only `libc` and `libandroid`, which every Android has; sound is AAudio, loaded at run time, and the
few things only Java can do (hiding the system's bars, asking where the notch is) are called through the
JNI table by hand. The frame goes straight into the window's buffer, each game pixel a whole number of
screen pixels, clear of the notch. On a television (`tough_tv`) the remote's d-pad and a gamepad's stick are
the arrow keys, the centre button Enter, A Space; a 320 x 180 dp drawable named `banner` among the Android
resources makes the APK a Google TV app as well. The back key is Esc; put aside (home, a call) the game waits, silent,
and is told when it is back (`tough_interrupted`). `plat_vibrate(ms, strength)` buzzes the phone's motor
(build with `--vibrate`). `plat_read_file` finds the game's files in the APK, and
`plat_beside_exe` names a file in the app's own folder, for a save.

A game can sell things through Google Play (`store_*` in `tough.h`: things kept for good, things used up,
subscriptions). Google Play takes payments only through its own library, Play Billing, so that is the one
library the engine lets in, and only into a game whose code calls `store_*`: the store's C code is an archive
the linker takes only when called, and only then does the Android build add the library, its permission and
the small Java class that talks to it (`engine/android/ToughStore.java`), shrunk by R8. A game that sells
nothing has none of it. The library and everything it needs are pinned with their SHA-256 in
`engine/android/billing.lock` (`tools/play_billing.py` moves them to a newer version). On a computer there is
no shop, unless the game is started with `--store-test`, a pretend shop for trying its screens
(`examples/shop.c`).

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

On a Mac, `build.sh` does the same with the system's own `clang` (`xcode-select --install`, used only
as a compiler) or Zig's, and can wrap the game in a `.app`:

```bash
./build.sh examples/city.c --run
```

```bash
./build.sh examples/glider.c --app
```

```bash
./build.sh --all
```

Output goes to `build/macos-arm64/` (or `--target macos-x64`; `--target macos-universal` puts both in one
program). `--app` makes a signed-for-this-Mac `.app`, with `--icon game.icns` (or a `.icns` with the main
file's name next to it, `main.c` → `main.icns`), `--resources DIR` (the
game's files, found by `plat_read_file`) and `--id com.you.game`. `build.ps1 -Target macos-arm64` (or
`macos-x64`) makes the same program from Windows with Zig; that path is not yet tested.

For Android, `--target android` makes an APK, and `--aab` the bundle Google Play takes. The tools are the
Android NDK's clang (as a compiler only) and the SDK's packers; a Unity editor's Android module has them all:

```bash
./build.sh examples/bounce.c --target android --install
```

```bash
./build.sh src/main.c --target android --name mygame --id com.you.mygame --title "My Game" --aab --keystore upload.jks --key-alias upload
```

The libraries are built for 16 KB pages, the APK targets the newest Android the SDK has, and
`./build_android.sh --help` lists the rest (version, icon, files, orientation, CPUs).

The same build runs on Windows in Git's bash (`bash build.sh src/main.c --target android ...`): the SDK, a JDK
and bundletool are found by themselves when they are unpacked under `%USERPROFILE%\Android` (`sdk`, `jdk`,
`bundletool`), and the JDK's `jar` stands in for `zip`, which that bash does not have.

A game kept in its own folder or repository builds with the same script: give it the game's main
file, an output folder and a name. The engine compiles one C file next to its own, so a bigger game
includes its other files from there.

```powershell
..\tough\build.ps1 C:\games\mygame\src\main.c -OutDir C:\games\mygame\build -Name mygame -Run
```

### Tough Launcher (macOS, Windows)

A window for the examples and the games on this machine: build, run and stop them with a click (or
Enter / B / R / Esc), the compiler's and the game's output live beside them, errors in red, warnings
in yellow. A click on an error opens the file at that line in VS Code (or Cursor; otherwise the default
text editor). It is a Tough program itself, built once:

```bash
./build.sh tools/launcher/launcher.c --app --name "Tough Launcher"
```

```bash
open "build/macos-arm64/Tough Launcher.app"
```

It finds the engine it was built from, its examples, and the games around it: a folder whose
`src/main.c` calls `tough_run`, up to two folders away from the engine's (`~/Documents/GitHub/mygame`,
`~/Documents/mygame/mygame`). Others are added with its **+** button. A game is built with this
engine's `build.sh` into its own `build/` folder and runs from its own folder, so its files (`assets/...`)
are found. The target (arm64 / x64 through Rosetta), the renderer (GPU, CPU, no GPU) and a `.app` bundle
are chosen in the window. macOS asks once for access to the Documents folder, which it lists. Its icon is
drawn in code by `tools/launcher/make_icon.py` (standard library only) into `launcher.icns`, and into
`logo.h`, from which the window draws it too. Behind the window's panes of dark glass, `backdrop.c` draws
the icon's machine big: smoke, a vortex of light, brass gears meshing. The whole look, for any launcher
on any system, is described in `tools/launcher/DESIGN.md`.

On Windows the same `launcher.c` builds with `sys_windows.c` (kernel32 and user32 declared by hand, as the
engine's platform layer does) into `ToughLauncher.exe`, with its icon from `launcher.ico` through
`launcher.rc`:

```powershell
.\tools\launcher\build.ps1
```

```powershell
.\tools\launcher\build.ps1 -Install C:\Tools\Tough
```

The first leaves it in `build\windows-x64\`; `-Install` also copies it to a folder that stays, for a
shortcut. Games are built with this engine's `build.ps1`. Started outside an engine's folder, it finds the
engine it was last pointed at: `%APPDATA%\Tough Launcher\launcher.txt`, the line `engine <folder>`.

## Examples

| Example | What it shows | Keys |
|---|---|---|
| `glider.c` | A glider over a 5.8 km city: ~20 000 buildings with generated facade textures, river and bridges, 6000 cars, 16 000 people, farmland, mountains, chase camera, minimap | arrows/WASD fly, Space motor, C camera, P autopilot |
| `city.c` | Procedural city of 4096 buildings, free flight, frustum culling, distance fog, near-plane clipping | WASD fly, arrows look, Q/E down/up, Shift fast, P autopilot |
| `sprites.c` | Fast-scrolling parallax layers and up to 50 000 alpha-blended sprites (`--sprites=N`) | up/down sprite count, left/right scroll speed |
| `bounce3d.c` | Bouncing beach ball: squash, roll, shadow | arrows orbit, Space kick, R reset |
| `bounce.c` | 2D balls with collisions, pixel-art scaling | click new ball, Space jump, R reset |
| `shop.c` | The store: a thing kept for good, coins used up, a subscription; Google Play on Android, `--store-test` a pretend shop on a computer (`--store-answer=cancel\|wait\|fail`) | click or 1 / 2 / 3 buy |
| `text.c` | Text from the machine's own fonts: both kinds of outline (TrueType, CFF), a variable font's weights, kerning, an outline, Chinese, Japanese and Korean from a collection's faces | `--font=path` the font for the lower half, `--face=N` |

Keys every example has: **G** GPU / CPU renderer, **F** toggles the 60 FPS limit, **+ / -** render
resolution, **F11** full screen (on a Mac also ⌃⌘F), **Esc** quit. The window can be resized or maximized.

Command line: `--window=1920x1080` window size (in pixels, also on a Retina screen), `--scale=N` screen pixels per rendered pixel,
`--threads=N` number of drawing threads, `--fps=N` frame limit, `--cpu` start on the CPU renderer,
`--gdi` don't use the GPU at all. `--shot` plays 150 simulation steps,
saves `tough_shot.bmp` and exits (also works on Linux without a display); `--shot --live` does it in real
time, so the numbers in the image are real; `--shotstep=N` takes it after N steps, `--shots=K --shotgap=G`
takes K of them G steps apart (`tough_shot_01.bmp` on). `python tools\bmp2png.py tough_shot.bmp shot.png` converts it.

## Performance

Windows x64, 1920x1080, unlimited frame rate. CPU: 12-thread desktop processor with AVX2; GPU: the same
desktop's graphics card.

| Example | CPU, 1 core | CPU, all cores | GPU |
|---|---|---|---|
| `city.c` (~1800 of 8000 meshes visible) | 53 FPS | 171 FPS | **1790 FPS** |
| `sprites.c`, 2000 sprites | 252 FPS | 439 FPS | **1860 FPS** |
| `sprites.c`, 20 000 sprites | — | 192 FPS | **~530 FPS** |
| `sprites.c`, 50 000 sprites | — | 90 FPS | **~220 FPS** |
| `bounce3d.c` | 285 FPS | 414 FPS | **2876 FPS** |

With tens of thousands of sprites the GPU is no longer the limit: recording the commands and uploading
the quads on the CPU is. Frames drawn by the CPU renderer are also shown through the GPU when there is
one, which is much faster than GDI (the 2D `bounce.c` went from 574 to ~3500 FPS on the CPU renderer).

## How drawing works

* `draw()` only **records** commands (`gfx_*`, `g3d_draw`). `g3d_draw` culls the mesh with its bounding
  sphere, transforms it, clips triangles against the near plane and sets up each triangle once.
* At the end of the frame the screen is split into **bands of 8 rows**. Commands are sorted into the
  bands they touch, and every core takes bands from a shared counter and runs their commands in the
  recorded order. No two threads ever write the same pixel, and the result is identical to drawing
  one command after another.
* The triangle rasterizer and the sprite blender work on **8 pixels per step** with the compiler's own
  vector types (SSE/AVX2 on x86-64, NEON on ARM64): no intrinsics headers, no libraries.
* Everything the CPU rasterizer interpolates is **perspective correct**: light and texture coordinates
  are interpolated divided by depth, and fog is computed from each pixel's own depth. The slopes come
  from the triangle's edges in view space, not from screen positions, so a kilometre-wide ground
  triangle that reaches behind the camera draws as cleanly as a small one, and the CPU and GPU images
  match.
* On the **GPU** the same queue is walked once, in order: 2D commands become quads (solid, gradient,
  sprite, circle, shadow and lit-ball shaders), consecutive meshes are grouped by mesh into **instanced**
  draws (the 8000 meshes of `city.c` become about a dozen draw calls), and the frame is drawn into a
  texture of the render size, then stretched to the window with point sampling. Images are packed into
  one texture atlas on first use; meshes are uploaded on first use, with shared vertices and an index
  buffer (a vertex is copied only where triangles of different colours meet at it).
* The meshes of a frame are grouped **once**, for every pass (the sun's two shadow cascades, the frame,
  the sea and the glass held back to the end), and all their instances go to the GPU in **one upload**;
  each draw picks its part of it, and buffers and textures are bound only when they change.
* A **big mesh** (radius over 48 m, over 2048 triangles: a town's quarter, the ground) is split on its
  first draw into parts, one per cell of a grid over it. Its GPU copy keeps the triangles part by part
  (the `Mesh` itself keeps its order), and each pass draws only the parts it sees: the frame those in
  the view, each shadow cascade those in its square. Nothing that would be seen is left out, so the
  picture is the same; far less is drawn.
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
`mesh_sphere`, `mesh_floor`, `mesh_box`, `mesh_grid`, or build your own with `mesh_vertex`,
`mesh_vertex_uv` and `mesh_tri`, or the blocks `mesh_add_tri`, `mesh_add_quad`, `mesh_add_box`. A mesh
can carry a texture (`mesh->texture`, any `Image`; mipmapped and anisotropic on the GPU), and
`g3d_draw_pose` draws it with yaw, pitch, roll, scale and a tint (`pose_set`); `g3d_visible` skips
whole groups at once. Cameras: orbit (`g3d_camera`), free (`g3d_camera_free`) or `g3d_camera_lookat`.
A texture can be an atlas (`tiles_x` x `tiles_y` equal tiles): each vertex names its tile with
`UV_TILE(n)` and the tile repeats on its own, so one mesh can carry many facades or road markings
in one draw. `mesh_free` gives a mesh back, GPU copy included, for worlds that build detail as the
camera moves. `plat_read_file` reads a whole file, looking next to the program first.

Text comes from the font files the machine already has; nothing is shipped and no library reads them.
`font_open(path)` opens one, `text_draw` writes UTF-8 with it at any size (kerned, smooth, in any colour,
with a soft shadow or an outline), `text_width` measures, and `font_style` gives a variable font's weights
and widths, or a slant. Both kinds of outline are read: TrueType's (`glyf`, quadratic curves) and CFF's
(`.otf`: cubic curves drawn by small programs, Type 2 charstrings with their subroutines; CID-keyed fonts
too). CFF is what Android's only font with Chinese, Japanese and Korean has,
`/system/fonts/NotoSansCJK-Regular.ttc`. That file is a collection: `font_open_face(path, n)` takes its
face *n* (`font_faces(path)` says how many there are). Noto Sans CJK's faces are 0 Japanese, 1 Korean,
2 Simplified Chinese, 3 Traditional Chinese: the same outlines, each face mapping a letter to the form its
country writes. `font_glyph(font, codepoint)` says whether a font has a letter, for picking another font
when it has not. Not read: CFF2 (a variable font with cubic outlines). Letters are placed one after
another, left to right: there is no shaping, so no Arabic, Hindi or Thai. `examples/text.c` shows all of
it (`text.exe --font=NotoSansCJK-Regular.ttc`): in white, Windows' TrueType fonts; in yellow, the same
lines from Noto Sans CJK's CFF outlines.

![text](docs/text.png)

Input: `key_down`, `key_hit`, `mouse_x`, `mouse_y`, `mouse_down` / `mouse_hit` (left button),
`mouse_right_down` / `mouse_right_hit` and `mouse_wheel` (notches since the last update). On a touch screen
`touch_count`, `touch_x`, `touch_y`, `touch_down` and `touch_hit` give every finger; the first finger is
the mouse too, so a game made for the mouse plays as it is. A drag keeps
reporting outside the window, and every key is let go when the window loses the focus.
`tough_parallel(fn, ctx, count)` runs your own work on every core; `tough_background(fn)` runs a slow
start (building a world) on a thread of its own while `update` and `draw` go on, so a game can show a
loading screen from its first frame (`tough_background_done()` says when it has finished).

Settings a game can offer, all applied live: `tough_render_scale` (percent of the window's pixels drawn,
stretched smoothly), `tough_msaa` (1, 2, 4 or 8 samples; `gpu_msaa_max()` says what the card takes),
`tough_shadow_size` (1024, 2048 or 4096 texels per cascade), `g3d_set_fov(degrees)`, `g3d_lights_max`
(how many of the frame's own lights are drawn), `tough_set_fps_limit`, `tough_vsync`,
`tough_set_fullscreen` and `tough_mouse_sens`. `plat_beside_exe(name)` is the path of a file next to
the program, for a settings file. With `tough_gpu_profile` on, `tough_gpu_ms[]` says how long the GPU
took for each part of the frame (the shadows, the 3D, the sea, the glass, 2D, showing it). The whole API
is in [engine/tough.h](engine/tough.h).

Every game opens with the engine's intro: under five seconds drawn in code at the window's own size (the
launcher's machine drafted on a blueprint stroke by stroke until the drawing becomes the thing, then MADE
WITH TOUGH), played by `tough_run` before the game's `init`.
Its sound is the game's choice: `tough_intro_sound = 0;` before `tough_run` and it plays silent. A `--shot`
run has no intro, so its steps are the game's own.

## Layout

```
engine/tough.h            the whole API
engine/base.c             memset/memcpy, strings, isqrt, random numbers (replaces libc)
engine/core.c             main loop, thread pool, input, window size, frame limiter, stats overlay
engine/gfx.c              command queue, band scheduler, 2D drawing, sprites, 3x5 font, BMP export
engine/g3d.c              3D: culling, transforms, clipping, fog, SIMD z-buffer rasterizer, meshes
engine/text.c             text from font files: TrueType and CFF outlines, collections, variable fonts, kerning
engine/phys.c             physics in the ground plane: boxes with mass, their contacts, impulses
engine/intro.c            the intro before every game: under five seconds drawn in code, its sound made here too
engine/platform_win32.c   Windows
engine/platform_linux.c   Linux / Raspberry Pi: system calls and thread start in x86-64 and ARM64 assembly
engine/platform_macos.c   macOS: AppKit window and events, AudioQueue, threads; libSystem only, the rest dlopen'ed
engine/platform_android.c Android: a NativeActivity's library; libc and libandroid only, AAudio dlopen'ed, JNI by its table
engine/gpu_d3d11.c        GPU back end: Direct3D 11 called through COM tables by hand, our HLSL shaders
engine/gpu_metal.c        GPU back end: Metal called through objc_msgSend by hand, our Metal shaders
engine/macos.h            what the two macOS files share: the Objective-C runtime, loaded at run time
engine/gpu_none.c         stand-in for platforms without a GPU back end yet
engine/store.c            the store: products, prices, what the player owns, what is still to be handed out
engine/store_play.c       its shop on Android: Google Play, through engine/android/ToughStore.java (JNI)
engine/store_try.c        its shop on a computer: none, or a pretend one (--store-test)
engine/android/           the store's Java class, and Google Play Billing pinned: billing.lock, .xml, .pro
examples/                 glider.c, city.c, sprites.c, bounce3d.c, bounce.c, text.c, shop.c
build_android.sh          the Android build: the libraries, the manifest, the APK and the bundle
tools/                    bmp2png.py (screenshot converter), crop_stack.py (compare screenshots),
                          play_billing.py (pins Google Play Billing and what it needs),
                          launcher/ (Tough Launcher: launcher.c, its system side in sys_macos.c and
                          sys_windows.c, its backdrop in backdrop.c, its icon drawn by make_icon.py into
                          launcher.icns, launcher.ico and logo.h; build.ps1 makes the Windows exe;
                          DESIGN.md describes the look)
lang/                     The Tough language: its own compiler (x86-64 machine code + PE writer) and the
                          first version of the engine written in it. See lang/build.ps1,
                          lang/tests/run_tests.py
```

## Roadmap

* GPU on Linux / Raspberry Pi (the kernel's DRM interface) and Android (Vulkan)
* Try the Android build on real phones, tablets and televisions
* Faster sprite submission on the GPU (write quads directly instead of through commands)
* Transform and cull meshes on every core too (today that part runs on the main thread)
* Try the Linux and Raspberry Pi builds on real hardware
* GPU timings (`tough_gpu_profile`) on Metal
* Texture mapping, level of detail, occlusion culling for big scenes
* Audio: our own mixer, with only a sound buffer from the platform layer
* A C back end for the Tough language: write game logic in Tough and run it on every platform

## License

[MIT](LICENSE): you can use, modify, distribute and sell Tough and the games you make with it, closed
source included. The only condition is keeping the license text with the code.
