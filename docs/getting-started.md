# Getting started

From nothing to a game of your own on the screen. It takes one tool (a C compiler) and one file.

- [1. Get a compiler](#1-get-a-compiler)
- [2. Run an example](#2-run-an-example)
- [3. Your first game](#3-your-first-game)
- [4. The three functions](#4-the-three-functions)
- [5. A game in its own folder](#5-a-game-in-its-own-folder)
- [6. Things every Tough program can do](#6-things-every-tough-program-can-do)
- [Where next](#where-next)

## 1. Get a compiler

Tough is plain C and needs nothing else: no libraries to install, no SDK.

**Windows.** The C compiler inside [Zig](https://ziglang.org) is used (and nothing else from Zig):

```powershell
winget install zig.zig
```

**macOS.** The system's own compiler:

```bash
xcode-select --install
```

(Zig works on a Mac too: `brew install zig`.)

Then get the engine:

```bash
git clone https://github.com/Snowlear/tough.git
```

## 2. Run an example

On Windows, in the engine's folder:

```powershell
.\build.ps1 examples\city.c -Run
```

On a Mac:

```bash
./build.sh examples/city.c --run
```

A city of 4096 buildings opens. Fly with WASD and the arrows; press **G** to switch between the graphics
card and the CPU renderer while it runs. The program is in `build/<target>/`.

Try the others the same way: `bounce.c` (2D), `bounce3d.c`, `sprites.c`, `glider.c`, `text.c`. The
[README](../README.md#examples) says what each shows.

## 3. Your first game

Make a file `hello.c` in the engine's `examples` folder:

```c
#include "tough.h"

static i64 x, prev_x, speed = 3;

static void init(void) {
    x = prev_x = 100;
}

static void update(void) {                   /* 60 times a second, always */
    prev_x = x;
    if (key_down(KEY_LEFT))  x -= speed;
    if (key_down(KEY_RIGHT)) x += speed;
    if (key_hit(KEY_SPACE))  speed = speed == 3 ? 8 : 3;
}

static void draw(void) {                     /* as often as the machine can */
    gfx_clear(0x14181F);
    gfx_rect((int)TOUGH_LERP(prev_x, x), 200, 40, 40, 0xE94F37);
    gfx_text(20, 20, "ARROWS MOVE, SPACE CHANGES SPEED", 2, 0xFFFFFF);
}

int tough_main(void) { return tough_run("Hello", 640, 360, init, update, draw); }
```

```powershell
.\build.ps1 examples\hello.c -Run
```

That is a whole game: a window, a loop, input, drawing. There is no `main`, no `#include <stdio.h>`, no
project file. `tough.h` is the only header, and it is the whole API.

## 4. The three functions

`tough_run(title, width, height, init, update, draw)` opens the window and calls your three functions.

| | Called | Does |
|---|---|---|
| `init` | Once, after the engine's intro | Builds what the game needs: meshes, images, sounds |
| `update` | 60 times a second, exactly | Moves the world. The same on every machine, fast or slow |
| `draw` | As often as it can | Records what to draw. Never changes the world |

Because `update` runs at a fixed 60 Hz and `draw` runs more often on a fast screen, keep the previous
position and let `draw` blend between the two: `TOUGH_LERP(previous, current)`. Every frame above 60 is
then a smoother one, and the game still plays the same everywhere.

Colours are `0xRRGGBB`. `gfx_w` and `gfx_h` are the frame's size now: read them every frame, because the
window can be resized.

## 5. A game in its own folder

A real game lives in its own folder or repository and builds with the engine's script: give it the main
file, an output folder and a name.

```
mygame/
    src/main.c          #include "tough.h", then #include "player.c", "levels.c" ...
    assets/             files the game reads with plat_read_file
```

```powershell
..\tough\build.ps1 C:\games\mygame\src\main.c -OutDir C:\games\mygame\build -Name mygame -Run
```

```bash
../tough/build.sh src/main.c --out build --name mygame --run
```

The engine compiles **one** C file next to its own, so a bigger game includes its other files from that
one (a "unity build"). That is also why builds are fast and need no makefile.

## 6. Things every Tough program can do

Keys, without a line of code: **G** GPU / CPU renderer, **F** the 60 FPS limit, **+ / -** render
resolution, **F11** full screen (on a Mac also ⌃⌘F), **Esc** quit. A game can take G and Esc for itself
(`tough_gpu_key = 0`, `tough_esc_quits = 0`).

On the command line:

| Flag | Does |
|---|---|
| `--window=1920x1080` | The window's size, in pixels |
| `--device=iphone-17-pro,landscape` | As if on that phone or tablet (`tough_devices` in `core.c`; or a size, `--device=1080x2400`): its pixels less the cutout's strip, a window of its shape, the mouse a finger, its frame rate, its rounded corners; `tough_touch_screen` is 1 |
| `--scale=N` | Screen pixels per rendered pixel |
| `--threads=N` | How many threads draw |
| `--fps=N` | A frame limit |
| `--cpu` | Start on the CPU renderer; `--gdi`: do not use the GPU at all |
| `--lastframe=PATH` | Launcher preview. In draw, set `tough_private_frame` to 1 on private frames and 0 on public frames. The last public preview is kept. This does not protect OS screenshots or explicit test shots. |
| `--shot` | Play 150 steps, save `tough_shot.bmp`, exit. For tests and pictures; also `--shotstep=N`, `--shots=K --shotgap=G`, `--shot --live` |
| `--nosound` | Silent; `--wav=file.wav` writes the sound to a file instead |
| `--guard` | Windows, for tests: memory that faults when it is touched after it was freed, or past its end |

`python tools\bmp2png.py tough_shot.bmp shot.png` turns a screenshot into a PNG.

A fault on Windows leaves a record in `crash.txt` beside the program; `python tools\crashaddr.py crash.txt`
names the function and the line. A bug that reads freed memory may pass unseen for a long time and then
crash on another machine (on Android every block is its own mapping, so it shows there first). Run the game,
or a test that drives it without a window, with `--guard` and such a bug stops where it happens. It is slow
and uses a great many addresses: not for playing.

## Where next

- [The API tour](api.md): 2D, 3D, text, sound, input, files, threads.
- [Building](building.md): every target, the options, the Tough Launcher.
- [Android](android.md): phones, tablets, Google TV, Google Play.
- [How it works](how-it-works.md): the two renderers, why it is fast, what is in each file.
- [The store](store.md) and [ads](ads.md): for a game that earns money.
