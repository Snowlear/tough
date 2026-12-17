# How it works

What is under the API: the rule the engine is built by, the two renderers, how each system is reached, and
what is in each file.

- [The rule](#the-rule)
- [Two renderers, one queue](#two-renderers-one-queue)
- [How a frame is drawn](#how-a-frame-is-drawn)
- [Time: 60 steps a second, any number of frames](#time-60-steps-a-second-any-number-of-frames)
- [Performance](#performance)
- [How each system is reached](#how-each-system-is-reached)
- [The one exception: Google's libraries](#the-one-exception-googles-libraries)
- [What is in each file](#what-is-in-each-file)

## The rule

**Nothing ready-made.** No C standard library, no third-party libraries, no SDK headers. Memory routines,
math, the sine table, the font reader, the thread pool, 2D drawing, the 3D rasterizer, the shaders and the
sound synthesis are all written here. The only code that talks to an operating system is in
`engine/platform_*.c` and `engine/gpu_*.c`, and it declares by hand the few system calls it uses.

What that buys: a game is one small program (a quarter of a megabyte for an example) that starts at once,
depends on nothing that can change under it, and can be read from top to bottom.

## Two renderers, one queue

When there is a graphics card, the engine draws on it, through the door the operating system itself
provides (Direct3D 11 on Windows, Metal on macOS, OpenGL ES 3 on Android), used only to run our own shaders. Without one, every
CPU core draws, 8 pixels at a time. A game does not change between the two: both execute the same command
queue, and **G** switches between them while the game runs.

## How a frame is drawn

* `draw()` only **records** commands (`gfx_*`, `g3d_draw`). `g3d_draw` culls the mesh with its bounding
  sphere, transforms it, clips triangles against the near plane and sets up each triangle once.
* On the **CPU**, at the end of the frame the screen is split into **bands of 8 rows**. Commands are sorted
  into the bands they touch, and every core takes bands from a shared counter and runs their commands in
  the recorded order. No two threads ever write the same pixel, and the result is identical to drawing one
  command after another.
* The triangle rasterizer and the sprite blender work on **8 pixels per step** with the compiler's own
  vector types (SSE/AVX2 on x86-64, NEON on ARM64): no intrinsics headers, no libraries.
* Everything the CPU rasterizer interpolates is **perspective correct**: light and texture coordinates are
  interpolated divided by depth, and fog is computed from each pixel's own depth. The slopes come from the
  triangle's edges in view space, not from screen positions, so a kilometre-wide ground triangle that
  reaches behind the camera draws as cleanly as a small one, and the CPU and GPU images match.
* On the **GPU** the same queue is walked once, in order: 2D commands become quads (solid, gradient,
  sprite, circle, shadow and lit-ball shaders), consecutive meshes are grouped by mesh into **instanced**
  draws (the 8000 meshes of `city.c` become about a dozen draw calls), and the frame is drawn into a
  texture of the render size, then stretched to the window. Images are packed into one texture atlas on
  first use; meshes are uploaded on first use, with shared vertices and an index buffer. The atlas only grows
  until it starts over, between frames, once three quarters full (every image then goes in again as it is
  drawn), so it never runs out in the middle of a frame. A game that makes a new image every frame (a panel
  whose size is animated) still makes it start over every few seconds: animate a picture's position, or draw
  it scaled (`gfx_sprite_scaled`), rather than making it anew at each size.
* The meshes of a frame are grouped **once**, for every pass (the sun's two shadow cascades, the frame, the
  sea and the glass held back to the end), and all their instances go to the GPU in **one upload**.
* A **big mesh** (radius over 48 m, over 2048 triangles: a town's quarter, the ground) is split on its
  first draw into parts, one per cell of a grid over it, and each pass draws only the parts it sees.
* An image freed while commands that draw it are still queued is kept until the frame has been drawn.

## Time: 60 steps a second, any number of frames

Game logic runs at a fixed **60 Hz**; each frame is drawn at the real moment between the last two steps
(`tough_alpha`, `TOUGH_LERP(previous, current)`), so every frame above 60 is a smoother one. The frame
rate is unlimited by default; `tough_set_fps_limit(60)`, `--fps=60` or **F** cap it.

The framebuffer follows the window: `gfx_w` and `gfx_h` are the current size. By default the engine
renders at the window's native resolution (`tough_set_pixel_scale(1)`); a pixel-art game calls
`tough_set_pixel_scale(-1)` to keep its original size and scale it up.

## Performance

Windows x64, 1920x1080, unlimited frame rate. CPU: a 12-thread desktop processor with AVX2; GPU: the same
desktop's graphics card.

| Example | CPU, 1 core | CPU, all cores | GPU |
|---|---|---|---|
| `city.c` (~1800 of 8000 meshes visible) | 53 FPS | 171 FPS | **1790 FPS** |
| `sprites.c`, 2000 sprites | 252 FPS | 439 FPS | **1860 FPS** |
| `sprites.c`, 20 000 sprites | — | 192 FPS | **~530 FPS** |
| `sprites.c`, 50 000 sprites | — | 90 FPS | **~220 FPS** |
| `bounce3d.c` | 285 FPS | 414 FPS | **2876 FPS** |

With tens of thousands of sprites the GPU is no longer the limit: recording the commands and uploading the
quads on the CPU is. Frames drawn by the CPU renderer are also shown through the GPU when there is one,
which is much faster than GDI (the 2D `bounce.c` went from 574 to ~3500 FPS on the CPU renderer).

## How each system is reached

| Target | Renderer | Display | Input | Threads |
|---|---|---|---|---|
| Windows x64 / ARM64 | GPU (Direct3D 11), CPU fallback | DXGI flip swap chain, GDI without a GPU | window messages | `CreateThread`, `WaitOnAddress` |
| macOS (Apple silicon / Intel) | GPU (Metal), CPU fallback | `CAMetalLayer`, Core Graphics without a GPU | AppKit events | `pthread`, `os_sync_wait_on_address` |
| Android 8.0+ (ARM64 / x86-64) | GPU (OpenGL ES 3), CPU fallback | an EGL surface on the window, the window's own buffer (`ANativeWindow`) without a GPU | fingers, keys, a remote, a gamepad | bionic `pthread`, `futex` |
| Linux x64, Raspberry Pi | CPU | `/dev/fb0` via raw system calls | `/dev/input/event*` | raw `clone` + `futex` |

**Windows.** `d3d11.dll` and `d3dcompiler_47.dll` ship with Windows; they are loaded at run time, and if
either is missing or the card is older than Direct3D 10 class, the engine quietly uses the CPU renderer.
Direct3D is called through its COM tables by hand.

**macOS.** The program links only `libSystem` (the system's own interface, as `kernel32` is on Windows).
AppKit, Metal, QuartzCore and AudioToolbox come with every Mac and are loaded at run time; Objective-C is
called through `objc_msgSend` by hand, and the shaders are our own Metal source, compiled by the system
when the game starts. Without Metal (or with `--gdi`) the CPU's frames are shown through Core Graphics. A
game's `C:\Windows\Fonts\...` paths work on the Mac too: the same faces from the system's font folder,
Segoe UI as San Francisco, Consolas as SF Mono.

**Android.** The game is a library the system's own `NativeActivity` loads: no SDK headers, and no Java of
ours but one empty class under that activity (`org.tough.ToughActivity`), there only so Google Play's
automatic protection has code to put its checks in. It links only `libc` and `libandroid`; sound is AAudio,
loaded at run time, and the few things only Java can do are called through the JNI table by hand.
`libEGL.so` and `libGLESv3.so` are loaded at run time too, and called through declarations written by hand;
the shaders are our own GLSL ES, compiled by the phone when the game starts. A phone without OpenGL ES 3
gets the CPU renderer, whose frame goes straight into the window's buffer. Either way each
game pixel is a whole number of screen pixels, clear of the notch. When Android takes the window away
(home, the screen off) only the EGL surface is dropped; if it takes the graphics memory too, meshes and
pictures are sent again when they are next drawn. The Android renderer is the cheap one: two samples per
pixel, 1024-texel shadows with four taps, the nearest lights per mesh and no light grid, no bloom, and a
sea that mirrors the sky only. More in [android.md](android.md).

The ES renderer can be run on a Linux desktop for testing (`engine/test/platform_linux_egl.c`, a test
file that uses libc, never part of a game): that is how its pictures were compared with the CPU's.

**Linux.** No X11 or Wayland: the program runs from a plain text console and switches it to graphics mode
itself. System calls and thread start are written in x86-64 and ARM64 assembly.

## The one exception: Google's libraries

Three things on Google Play can only be done through Google's own code: taking a payment (Play Billing),
showing AdMob's ads, with the consent form the law asks for, and Play Games' saves and achievements (Play Games
Services). The engine treats them as it treats Direct3D: the one door the platform offers, used only where
needed.

They are kept strictly apart from everything else:

1. The C code (`store*.c`, `ads*.c`, `cloud*.c`) is built into an **archive**. The linker takes a part only
   into a game whose code calls `store_*`, `ads_*`, or `cloud_*` and `achievement_*`.
2. The Android build looks for `store_start`, `ads_start` and `cloud_start` in the finished library. Only when
   one is there does it add Google's library for it, its permissions, its manifest entries and the engine's
   small Java class that talks to it (`engine/android/ToughStore.java`, `ToughAds.java`, `ToughCloud.java`).
3. Every file of those libraries is named with its SHA-256 in `engine/android/*.lock`; the build downloads
   only those files, and only a file whose hash matches.
4. R8 shrinks the added code to what is used.

A game that sells nothing, shows no ads and has no Play Games has none of it, down to the byte. See
[the store](store.md), [ads](ads.md) and [Play Games](cloud.md).

The network (`net_*`, [docs](net.md)) needs no library: it is the system's own HTTPS, and only asks for the
`INTERNET` permission, in a game that calls `net_post`.

## What is in each file

```
engine/tough.h            the whole API
engine/base.c             memset/memcpy, strings, isqrt, random numbers (replaces libc)
engine/core.c             main loop, thread pool, input, window size, frame limiter, stats overlay
engine/gfx.c              command queue, band scheduler, 2D drawing, sprites, 3x5 font, BMP export
engine/g3d.c              3D: culling, transforms, clipping, fog, SIMD z-buffer rasterizer, meshes
engine/text.c             text from font files: TrueType and CFF outlines, collections, variable fonts, kerning
engine/audio.c            sound: synthesis helpers, voices, the mixer, sound placed in the world
engine/phys.c             physics in the ground plane: boxes with mass, their contacts, impulses
engine/intro.c            the intro before every game: drawn in code, its sound made here too
engine/platform_win32.c   Windows
engine/platform_linux.c   Linux / Raspberry Pi: system calls and thread start in assembly
engine/platform_macos.c   macOS: AppKit window and events, AudioQueue, threads; libSystem only
engine/platform_android.c Android: a NativeActivity's library; libc and libandroid only, JNI by its table
engine/gpu_d3d11.c        GPU back end: Direct3D 11 through COM tables by hand, our HLSL shaders
engine/gpu_metal.c        GPU back end: Metal through objc_msgSend by hand, our Metal shaders
engine/gpu_gles.c         GPU back end: OpenGL ES 3 and EGL declared by hand, our GLSL ES shaders (Android)
engine/gpu_none.c         stand-in for platforms without a GPU back end yet
engine/test/              test only: the ES back end on a Linux desktop, without a window
engine/macos.h            what the two macOS files share: the Objective-C runtime, loaded at run time

engine/store.c, store.h   the store: products, prices, what the player owns, what is still to be handed out
engine/store_play.c       its shop on Android: Google Play, through ToughStore.java
engine/store_try.c        its shop on a computer: none, or a pretend one (--store-test)
engine/ads.c, ads.h       ads: whether they may be shown, which are loaded, how the last one ended
engine/ads_admob.c        their network on Android: AdMob and the consent form, through ToughAds.java
engine/ads_try.c          their network on a computer: none, or pretend ones (--ads-test)
engine/net.c, net.h       the network: a small HTTPS POST, sent in the background, asked about by its id
engine/net_android.c      its sending on Android: java.net, called from C
engine/net_win32.c        its sending on Windows: WinHTTP
engine/net_macos.c        its sending on macOS: NSURLSession
engine/net_none.c         Linux: none
engine/cloud.c, cloud.h   Play Games: signed in or not, the one read or write of a save going on, achievements
engine/cloud_play.c       Play Games on Android: Play Games Services, through ToughCloud.java
engine/cloud_try.c        on a computer: none, or a pretend cloud (--cloud-test)
engine/android/           ToughStore.java, ToughAds.java, ToughCloud.java, and Google's libraries pinned:
                          billing.* (the store), ads.* (ads), both.* (a game with both), games.* (Play
                          Games), and each with -games: .lock, .xml, .pro

examples/                 glider.c, city.c, sprites.c, bounce3d.c, bounce.c, text.c, shop.c, ads.c, send.c, cloud.c
build.ps1, build.sh       the build for Windows / Linux, and for macOS
build_android.sh          the Android build: the libraries, the manifest, the APK and the bundle
tools/                    bmp2png.py (screenshot converter), crop_stack.py (compare screenshots),
                          play_libs.py (pins Google's libraries and what they need),
                          launcher/ (the Tough Launcher)
lang/                     the Tough language: its own compiler (x86-64 machine code + PE writer) and the
                          first version of the engine written in it
docs/                     these pages, and the pictures
```
