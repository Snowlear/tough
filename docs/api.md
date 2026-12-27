# The API tour

Everything a game can call is in one header, [engine/tough.h](../engine/tough.h), with a comment on every
line. This page is the map: what there is, in the order a game usually needs it. For exact arguments, read
the header.

- [The shape of a program](#the-shape-of-a-program)
- [Numbers](#numbers)
- [2D drawing](#2d-drawing)
- [Images and sprites](#images-and-sprites)
- [Text](#text)
- [3D](#3d)
- [Input](#input)
- [Sound](#sound)
- [Physics](#physics)
- [Files, time, the machine](#files-time-the-machine)
- [Threads](#threads)
- [Settings a game can offer](#settings-a-game-can-offer)
- [The intro](#the-intro)
- [Earning money](#earning-money)

## The shape of a program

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
    gfx_vgradient(0, gfx_h, 0x202040, 0x6070A0);
    g3d_begin();                               /* 3D: clear the depth buffer */
    g3d_fog(0x6070A0, 50 * FX, 200 * FX);      /* optional; nothing beyond 200 units is drawn */
    g3d_camera(0, 0, 0, yaw, pitch, 10 * FX);  /* orbit camera */
    g3d_draw(ball, 0, TOUGH_LERP(prev_y, y), 0, FX, FX, FX, 0, 0);
    tough_draw_stats(10, 10, 2);               /* FPS, draw and present time, resolution, cores */
}
int tough_main(void) { return tough_run("My game", 640, 360, init, update, draw); }
```

`update` moves the world at a fixed 60 Hz; `draw` only records what to draw, and blends between the last
two steps with `TOUGH_LERP(previous, current)`. `tough_ticks` counts the steps since the start;
`tough_quit()` ends the run.

## Numbers

There is no C library, so the engine brings its own small set (`base.c`): `mem_copy`, `mem_set`, `str_len`,
`str_int` (a number as text), `str_to_int`, `str_find`, `isqrt`, `rand_seed`, `rand_range`, `rand_u64`.

- Types are `i32`, `i64`, `u8`, `u32`, `f32`, `usize`.
- Colours are `0xRRGGBB`; `rgb(r, g, b)` builds one.
- 3D lengths are **16.16 fixed point**: `FX` is 1.0, `fmul(a, b)` multiplies two of them.
- Angles are **1024 units per full turn** (`fsin`, `fcos`). The free camera takes fine angles, 1024 × 256
  per turn (`fsin_fine`), so slow turns stay smooth.

## 2D drawing

`gfx_w` and `gfx_h` are the frame's size; read them every frame.

| Call | Draws |
|---|---|
| `gfx_clear(color)` | The whole frame |
| `gfx_rect`, `gfx_hline`, `gfx_pixel` | Rectangles, lines of one row, points |
| `gfx_vgradient(y0, y1, top, bottom)` | A sky |
| `gfx_circle`, `gfx_ball`, `gfx_shadow` | A disc, a lit ball, a soft shadow |
| `gfx_text(x, y, text, scale, color)`, `gfx_text_shadow`, `gfx_text_width` | The built-in 3x5 pixel font: capitals, digits, signs |
| `tough_draw_stats(x, y, scale)` | FPS and timings, for while you work |

By default the frame is the window's own resolution. A pixel-art game calls `tough_set_pixel_scale(-1)` to
keep its original size and have it scaled up in whole pixels.

## Images and sprites

An `Image` is pixels the game makes itself (`image_new(w, h)`, then write `img->px`) or captures from the
frame (`image_capture`). Draw it with `gfx_sprite(img, x, y)` (alpha-blended), `gfx_sprite_scaled`,
`gfx_sprite_tint` or `gfx_blit`; `image_free` gives it back. On the GPU all images share one texture
atlas, so thousands of sprites are a handful of draws.

When the frame changes size (a resized window, a phone turned round) the old picture is lost, unless the
game sets `gfx_keep_old = 1`: then the last frame drawn at the old size is left in `gfx_old`, for passing
from the old picture to the new one. The game owns it: `image_free(gfx_old); gfx_old = 0;` when done.

## Text

Text comes from the font files the machine already has; nothing is shipped and no library reads them.

```c
Font *f = font_open("C:\\Windows\\Fonts\\segoeui.ttf");   /* the same path works on a Mac */
text_draw(f, 32, 40, 80, "Merhaba, 世界", 0xFFFFFF, TEXT_SHADOW, 0x000000, 0);   /* 32 pixels high, at 40, 80 */
```

The text is UTF-8, at any size, with a soft shadow or an outline (`TEXT_SHADOW`, `TEXT_OUTLINE`) and any
space between its letters. `text_width` measures, `font_style` gives a variable font's weights and widths or
a slant, and `text_image` draws a line into an `Image` to keep. Both kinds of outline are read: TrueType's and CFF's (`.otf`). A font
collection (`.ttc`) is opened by face: `font_open_face(path, n)`, `font_faces(path)`. Android's
`/system/fonts/NotoSansCJK-Regular.ttc` holds Japanese (0), Korean (1), Simplified Chinese (2) and
Traditional Chinese (3). `font_glyph(font, codepoint)` says whether a font has a letter, for picking another
when it has not.

Letters are placed one after another, left to right: there is no shaping, so no Arabic, Hindi or Thai.
[examples/text.c](../examples/text.c) shows all of it.

![text](text.png)

## 3D

Call `g3d_init()` once, then each frame `g3d_begin()`, a camera, and `g3d_draw` for each mesh.

- **CPU depth**: after `gfx_flush()`, `g3d_cpu_depth()` borrows the row-major buffer until the next frame or resize.
  Each pixel stores inverse camera-space depth, zero where empty. Null on GPU or when the size does not match.
- **Meshes**: `mesh_sphere`, `mesh_floor`, `mesh_box`, `mesh_grid`, or build your own with `mesh_new`,
  `mesh_vertex`, `mesh_vertex_uv`, `mesh_tri`, or the blocks `mesh_add_tri`, `mesh_add_quad`,
  `mesh_add_box`. `mesh_free` gives one back, GPU copy included.
- **Textures**: `mesh->texture` is any `Image` (mipmapped and anisotropic on the GPU). It can be an atlas
  (`tiles_x` × `tiles_y`): each vertex names its tile with `UV_TILE(n)` and the tile repeats on its own, so
  one mesh carries many facades in one draw.
- **Cameras**: orbit (`g3d_camera`), free (`g3d_camera_free`), or `g3d_camera_lookat`. `g3d_set_fov`.
- **Drawing**: `g3d_draw(mesh, x, y, z, sx, sy, sz, rx, ry)`: where, how big, turned how; `g3d_draw_pose`
  with yaw, pitch, roll, scale and a tint (`pose_set`). `g3d_visible` skips whole groups at once.
- **Light and air**: `g3d_fog`, `g3d_sun`, `g3d_shadows(1)` (the sun's shadows, GPU), `g3d_light` (a
  frame's own lights), water and glass materials (`mesh->material`, GPU).

The engine culls each mesh with its bounding sphere, clips against the near plane, and on the GPU groups
the same mesh into instanced draws. [How it works](how-it-works.md) has the details.

## Input

| Call | Gives |
|---|---|
| `key_down(k)`, `key_hit(k)` | Held now / pressed since the last update. Keys are `KEY_A` ... `KEY_Z`, `KEY_0` ... `KEY_9`, `KEY_SPACE`, `KEY_ENTER`, `KEY_LEFT`, `KEY_ESC` ... (not characters: `'A'` is another key) |
| `text_typed()` | The letters typed since the last update, as UTF-8 (`""` none): the keyboard layout's own letters (ğ, ş, ı, İ on a Turkish one), for typing a name. Backspace and Enter stay keys (`key_hit`). Windows so far; elsewhere `""`, and a phone game draws its own keyboard |
| `text_input_begin(title, initial, max)`, `text_input_text()`, `text_input_state()`, `text_input_end()` | A line typed with the device's own keyboard: on Android the system's keyboard over the game (a small dialog with a text field: suggestions, accents, every language), on a computer the keyboard as it is (Enter done, Esc cancel, Backspace). The state is `TEXT_EDITING`, `TEXT_DONE` or `TEXT_CANCELLED`. Only a game that calls it has it; on Android only then is `org.tough.ToughText` packed. macOS and Linux take Enter, Esc and Backspace but not letters yet; there is no iOS platform |
| `mouse_x()`, `mouse_y()`, `mouse_down()`, `mouse_hit()` | The pointer, the left button |
| `mouse_samples(&samples)` | Ordered left-button or first-finger drag events since the last update. Pass a `const MouseSample *samples` by address. The returned count covers presses (hit and down), moves (down), and releases (neither), with x and y in framebuffer pixels. Read during update only. A negative count means cancel the stroke (focus loss, Android cancellation or more than 256 events). |
| `tough_step_time`, `tough_steps_left` | Under `TOUGH_SAMPLE_TIME`. When a slow picture brings several update steps at once, the first gets every touch. On Android each sample carries its moment `t`: one with `t > tough_step_time`, while `tough_steps_left` is not 0, belongs to a later step of the same picture. For a game that counts how long a touch was held. `t` is 0 elsewhere. |
| `mouse_right_down()`, `mouse_right_hit()`, `mouse_wheel()` | The right button, wheel notches since the last update |
| `mouse_dx()`, `mouse_dy()` | Movement, for looking round (`tough_mouse_look`) |
| `touch_count()`, `touch_x(i)`, `touch_y(i)`, `touch_down(i)`, `touch_hit(i)` | Every finger on a touch screen |

The first finger is the mouse too, so a game made for the mouse plays on a phone as it is. On a television
the remote and a gamepad are the arrow keys, Enter and Space (`tough_tv`). `tough_touch_screen` is 1 on a
phone or tablet, also one played on a computer with `--device=` (`tough_device` then names it): show the
thumbs' buttons by it, not by the system's name.

## Sound

Sounds are **made in code**, not loaded: a `Sound` is samples the game builds with the `synth_*` helpers.

```c
Sound *beep = sound_new(0.3f);
synth_tone(beep, 0, 0, 880, 440, WAVE_SINE, 0.8f);     /* a glide from 880 to 440 Hz */
synth_adsr(beep, 0.01f, 0.05f, 0.6f, 0.2f);
int voice = snd_play(beep, 1.0f, 0.0f, 1.0f, 0);       /* volume, pan, pitch, loop */
```

Helpers: `synth_tone`, `synth_adsr`, `synth_decay`, `synth_lowpass` / `highpass` / `bandpass`,
`synth_drive`, `synth_echo`, `synth_loopable`, `synth_add`, `synth_normalize`. A voice can be changed while
it plays (`snd_set`, `snd_pan`, `snd_stop` with a fade, `snd_queue` for the next piece of music), or placed
in the world: `snd_play3d` and `audio_listener` give distance, direction and Doppler. `audio_volume` is the
master volume.

## Physics

`phys.c` is rigid bodies seen from above: boxes with a mass, colliding with impulses (bounce, friction, the
turn a hit off the centre gives). `Body2`, `body2_contact`, `body2_collide`. It is what a top-down car game
needs; a platformer's rules are usually a few lines of the game's own.

## Files, time, the machine

| Call | Does |
|---|---|
| `plat_read_file(path, &size)` | A whole file, looked for next to the program first (in the APK on Android, in the `.app` on a Mac). Free it with `plat_free(p, size + 1)` |
| `plat_write_file(path, data, size)` | Writes one |
| `plat_write_file_atomic(path, data, size, replace)` | Windows and Android with `TOUGH_ATOMIC_WRITE`. Writes and flushes a temporary file alongside a small save. Returns 1 when published. Pass 0 to create only, 1 to allow replacement. Use a single writer and a path from `plat_beside_exe`. A failed write leaves the previous file intact. A process kill can leave an unused temporary file. No guarantee against loss of power. |
| `plat_beside_exe(name)` | The full path of a file next to the program (the app's own folder on Android): for saves and settings |
| `plat_now_us()`, `plat_sleep_ms(ms)` | The clock for measuring: it counts up from some moment and says no date |
| `plat_utc_seconds()` | The wall clock, under `TOUGH_UTC`: seconds since 1970-01-01 00:00 UTC, the same in every time zone. Divided by 86400 it is the UTC day, for a daily puzzle. The player can set the clock, so it may jump forward or back |
| `plat_has_arg("--flag")`, `plat_arg("--name=")` | The command line |
| `plat_language()` | The machine's language, for a game in several |
| `plat_locale_tag()` | Android only under `TOUGH_LOCALE_TAG`. First app resource locale on the game thread, including script and region when provided. Static buffer, up to 127 bytes on subtag boundaries. Falls back to `plat_locale()` on Java failure or before API 24. |
| `plat_poll_locale(force)` | Android only under `TOUGH_POLL_LOCALE`. On the game thread, consume the latest create, resume or configuration notification. Nonzero `force` reads immediately. Returns null while idle or on failure. Uses the same static buffers as `plat_locale_tag()`, with language and country only before API 24. Copy the tag if keeping it. |
| `plat_private_screen(on)` | Android only, under `TOUGH_PRIVATE_SCREEN`. On the game thread. 1 sets the window's `FLAG_SECURE`: its contents stay out of the recent apps' picture, screenshots, recordings and displays that are not secure. 0 clears it. For a screen only its holder may see. The game must still hide its own secrets when it is interrupted. |
| `tough_under_cutout`, `plat_safe_insets(&l, &t, &r, &b)` | Android only, under `TOUGH_SAFE_INSETS`. Set `tough_under_cutout = 1` in `tough_main` and the frame fills the whole window, so a background can run on behind the camera. The game then keeps its words, buttons and play clear itself: `plat_safe_insets` gives the camera's strip at each side, in the pixels of `plat_view_size` (0 where there is none). Ask on every update: the strip is known only once the window is up and moves as the phone turns. Before Android 15 the window reaches under the camera only if the game's theme asks for it: see [Android](android.md). |
| `plat_density_dpi()` | Android only, under `TOUGH_DENSITY_DPI`. Read on the game thread. Logical density from the current configuration, or 0 if unknown. For a positive result, multiply `plat_view_size` by 160 and divide by this density to get usable dp. The view already excludes cutouts, unless `tough_under_cutout` is set. Framebuffer pixels may be scaled. |
| `plat_vibrate(ms, strength)` | A buzz of the phone (Android, built with `--vibrate`) |
| `plat_alloc(size)`, `plat_free(p, size)` | Memory, straight from the system |

## Threads

`draw` is already spread over every core by the engine. For the game's own work:
`tough_parallel(fn, ctx, count)` runs it on every core and waits; `tough_background(fn)` runs a slow start
(building a world) on a thread of its own while `update` and `draw` go on, so a game can show a loading
screen from its first frame (`tough_background_done()` says when it has finished).

## Settings a game can offer

All applied live: `tough_render_scale` (percent of the window's pixels drawn, stretched smoothly),
`tough_msaa` (1, 2, 4 or 8 samples; `gpu_msaa_max()` says what the card takes), `tough_shadow_size`,
`g3d_set_fov(degrees)`, `g3d_lights_max`, `tough_set_fps_limit`, `tough_vsync`, `tough_set_fullscreen`,
`tough_mouse_sens`. With `tough_gpu_profile` on, `tough_gpu_ms[]` says how long the GPU took for each part
of the frame.

## The intro

Every game opens with the engine's intro: under five seconds drawn in code at the window's own size, then
MADE WITH TOUGH, played by `tough_run` before the game's `init`. Its sound is the game's choice:
`tough_intro_sound = 0;` before `tough_run` and it plays silent. A `--shot` run has no intro.

Set `tough_intro_tap = 1;` before `tough_run` to let a new tap or left click shorten the intro.
The default is off. With this option on, the engine waits for all fingers to lift before accepting
a press. A tap in the first 3.2 seconds eases the animation into the closing logo over half a second
and fades the intro sound over 0.4 seconds. The final second plays at normal speed. Later taps
leave the timing alone. A finger or left button still held at the end must be pressed again to
interact with the next screen. The game's own intro still starts from its first frame.

## Earning money

Two parts are there only for a game that calls them:

- [The store](store.md): `store_*`, purchases through Google Play.
- [Ads](ads.md): `ads_*`, Google AdMob with its consent form.
- [The network](net.md): `net_*`, a small HTTPS POST to the game's own server.
- [Play Games](cloud.md): `cloud_*` and `achievement_*`, saves in the cloud, achievements, Sidekick.
