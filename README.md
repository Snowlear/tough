# Tough

A 2D/3D game engine written from scratch, as close to the machine as practical.

**The rule: nothing ready-made.** No C standard library, no third-party libraries, no SDK headers. Memory
routines, math, the font reader, the thread pool, 2D drawing, the 3D rasterizer, the shaders and the sound
are all written here. A game is one small program that starts at once and depends on nothing.

**Two renderers, one engine.** With a graphics card the engine draws on it (Direct3D 11 on Windows, Metal
on macOS, OpenGL ES 3 on Android, running our own shaders). Without one, every CPU core draws, 8 pixels at a time. Games don't
change between the two, and **G** switches between them while the game runs.

| `examples/city.c` — 4096 buildings | `examples/sprites.c` — thousands of sprites |
|---|---|
| ![city](docs/city.png) | ![sprites](docs/sprites.png) |
| **`examples/bounce3d.c`** | **`examples/bounce.c`** |
| ![3D](docs/bounce3d.png) | ![2D](docs/bounce.png) |

## Try it in two minutes

On Windows, get the compiler (the one inside [Zig](https://ziglang.org); nothing else of Zig is used):

```powershell
winget install zig.zig
```

```powershell
.\build.ps1 examples\city.c -Run
```

On a Mac, with the system's own compiler (`xcode-select --install`):

```bash
./build.sh examples/city.c --run
```

There is nothing else to install. → [Getting started](docs/getting-started.md)

## Engine version

For a Tough release, update `TOUGH_VERSION` in [engine/tough.h](engine/tough.h) to `MAJOR.MINOR.PATCH`
using decimal numbers. Rebuild games to show the new version at the bottom of the Tough intro.
The intro adds the lowercase `v`. Game versions and store build numbers are managed separately.

## A whole game

```c
#include "tough.h"

static i64 x, prev_x;

static void init(void)   { x = prev_x = 100; }
static void update(void) {                               /* 60 times a second, on every machine */
    prev_x = x;
    if (key_down(KEY_LEFT))  x -= 3;
    if (key_down(KEY_RIGHT)) x += 3;
}
static void draw(void) {                                 /* as often as the machine can */
    gfx_clear(0x14181F);
    gfx_rect((int)TOUGH_LERP(prev_x, x), 200, 40, 40, 0xE94F37);
}
int tough_main(void) { return tough_run("Hello", 640, 360, init, update, draw); }
```

One header, three functions, no project file. → [The API tour](docs/api.md)

## What is in it

| | |
|---|---|
| **2D** | Rectangles, gradients, sprites with alpha, tints and scaling, a built-in pixel font; tens of thousands of sprites a frame |
| **3D** | Meshes you build in code, textures and atlases, fog, sun shadows, lights, water and glass; culling and instancing done for you |
| **Text** | The machine's own fonts, read by the engine: TrueType and CFF, variable weights, kerning, Chinese, Japanese and Korean |
| **Sound** | Made in code with a small synthesizer; voices, music queues, sound placed in the world |
| **Input** | Keyboard, mouse, multi-touch, a television remote, a gamepad |
| **Threads** | Drawing on every core without a line from the game; `tough_parallel` and `tough_background` for its own work |
| **Phones** | Android 8.0+: an APK or a Google Play bundle from one command; tablets and Google TV from the same package |
| **Money** | Purchases through Google Play (`store_*`) and AdMob ads with the consent form (`ads_*`): each only in a game that calls it |
| **Network** | A small HTTPS POST to the game's own server (`net_*`), by the system's own HTTPS: only in a game that calls it |
| **Local network** | UDP between devices on the same Wi-Fi (`lan_*`), broadcasts included, no server: only in a game that calls it |
| **Play Games** | Saves in the cloud (`cloud_*`), achievements (`achievement_*`), Play Games Sidekick: only in a game that calls them |

## Platforms

| Target | Renderer | Status |
|---|---|---|
| Windows x64 / ARM64 | **GPU (Direct3D 11)**, CPU fallback | ✅ builds, x64 tested |
| macOS (Apple silicon / Intel) | **GPU (Metal)**, CPU fallback | ✅ builds, Apple silicon tested |
| Android 8.0+: phones, tablets, Google TV | **GPU (OpenGL ES 3)**, CPU fallback | ✅ APK and Google Play bundle; the CPU path tested on a phone and on the emulator, the GPU path not yet tried on a phone |
| Linux x64, Raspberry Pi | CPU | ✅ builds, not yet tested on hardware |

Every target is built from one machine. → [Building](docs/building.md) · [Android](docs/android.md)

## Examples

| Example | What it shows |
|---|---|
| `glider.c` | A glider over a 5.8 km city: ~20 000 buildings, river and bridges, 6000 cars, 16 000 people, mountains |
| `city.c` | A procedural city of 4096 buildings, free flight, fog |
| `sprites.c` | Parallax layers and up to 50 000 alpha-blended sprites |
| `bounce3d.c` | A bouncing beach ball: squash, roll, shadow |
| `bounce.c` | 2D balls with collisions, pixel-art scaling |
| `text.c` | Text from the machine's fonts, in many scripts |
| `shop.c` | The store: something kept, something used up, a subscription |
| `ads.c` | Ads: a full screen one, a rewarded one, a banner, the privacy button |
| `send.c` | The network: a JSON POST over HTTPS, and its answer |
| `lan.c` | The local network: copies find each other, ping and answer |
| `cloud.c` | Play Games: progress saved in the cloud and read back, an achievement |

Keys every example has: **G** GPU / CPU, **F** the 60 FPS limit, **+ / -** render resolution, **F11** full
screen, **Esc** quit.

## The guides

| | |
|---|---|
| [Getting started](docs/getting-started.md) | From nothing to your own game on the screen |
| [The API tour](docs/api.md) | What a game can call: 2D, 3D, text, sound, input, files, threads |
| [Building](docs/building.md) | Every target, every option, a game in its own folder, the Tough Launcher |
| [Android](docs/android.md) | Phones, tablets, Google TV; signing; what Google Play asks for |
| [The store](docs/store.md) | Selling things through Google Play |
| [Runbooks](runbooks/) | Jobs done step by step, for a person or an agent: [signed builds without a prompt, uploads to a Play testing track](runbooks/play-test-track.md) |
| [Ads](docs/ads.md) | AdMob ads and the consent form; what the engine does and what is yours to do |
| [The network](docs/net.md) | Sending to the game's own server: an HTTPS POST in the background |
| [The local network](docs/lan.md) | UDP between devices on one network: finding each other, playing without a server |
| [Play Games](docs/cloud.md) | Saves in the cloud, achievements, Sidekick; setting it up in Play Console |
| [How it works](docs/how-it-works.md) | The renderers, the frame, performance, each system, each file |

The whole API, with a comment on every line, is [engine/tough.h](engine/tough.h).

## A game that earns nothing carries nothing

The store, the ads and Play Games need Google's own libraries on Android: there is no other way to take a
payment, show an AdMob ad or keep a save in Play Games. They are the engine's one exception to "nothing
ready-made", and they are kept out of every game that does not ask for them. The code is linked, and the
libraries, permissions and classes are packed, **only when the game itself calls `store_*`, `ads_*` or
`cloud_*`**. A game without ads has no ad library, no
advertising id permission, nothing for Google Play to find. → [How it works](docs/how-it-works.md#the-one-exception-googles-libraries)

## Roadmap

* GPU on Linux / Raspberry Pi (the kernel's DRM interface)
* Try the Android GPU renderer on real phones; then the light grid, bloom and the sea's reflections there
* Try the ads on real phones; try Android on more phones, tablets and televisions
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
