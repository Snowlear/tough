# Tough Launcher: the design

This file is the full description of how Tough Launcher looks. Any launcher for Tough, on any
system, should look this way. Read it before you change how a launcher looks or build one for
another system. The macOS launcher in this folder is the reference: `launcher.c`, `backdrop.c`,
`make_icon.py`. Every number below is taken from that code. If you change the look, change this
file too.

## The idea

The launcher should read as **an engineering marvel**: a precise machine made with care. It has:

- **Brass clockwork.** Gears whose teeth really mesh, dials and fine scales.
- **A vortex of light** turning into the depth, in a deep blue space with smoke and a few sparks.
- **The engine's cube** in the middle of the icon. Each of its three faces says one thing the
  launcher does.

The mood is grand and cinematic, like the opening of a science-fiction series, but **every element
is our own**. Do not use any logo, prop, ship, emblem, title lettering or other recognisable element
from an existing show or game. Clockwork, vortex and cube are general motifs; keep them our own.

Inside the window, the machine stays **behind**. It is dim, lies under panes of dark glass, and
never competes with text. The controls are flat, calm and dark. The backdrop gives the depth.

Everything is drawn in code from shapes: signed distances with a one-pixel smooth edge. There are
no image files made in other tools, no third-party libraries and no fonts shipped with the app.
That is a rule of the whole engine.

## The palette

### The machine (icon and backdrop)

| Name | Hex | Role |
|---|---|---|
| DEEP | `#0E1F45` | icon background, middle |
| EDGE | `#05070E` | icon background, edges |
| BG_IN / BG_OUT | `#0D1730` / `#05070D` | window backdrop: near the machine / far from it |
| GLOW | `#3F86FF` | the blue light round the machine's middle |
| CORE | `#BFE3FF` | the bright centre; the rays |
| CYAN | `#4CC9FF` | vortex threads, orbits, sparks, smoke |
| VIOLET | `#7A5CFF` | vortex threads, smoke |
| AMBER | `#FFB25C` | rare warm threads in the vortex |
| BRASS_D | `#6B4E22` | brass in shadow; the groove; the hubs' rings |
| BRASS_L | `#C9A257` | brass in light |
| BRASS_HI | `#FFE6A8` | brass highlight and bevel |
| STEEL | `#9DB6DD` | the fine scale; the bearings on the orbits |

Brass is lit from the **top left**: `light = 0.5 + 0.5 cos(angle + 135°)`. The colour goes from
BRASS_D to BRASS_L with the light. A bright band runs along the middle of each part, and the outer
edge gets a BRASS_HI bevel facing the light.

### The cube

| Face | Top of face → bottom | Mark | Mark colour |
|---|---|---|---|
| Top | `#B4D3FF` → `#8DB9FF` | a gear with 8 teeth: the engine, building | `#1F4AA8` |
| Left | `#4F90FF` → `#2F6BDC` | `>_`: the build's log | white |
| Right | `#2A5BC4` → `#183C8C` | a play triangle: running | white |

Each face has a polished edge: white at 35%, fading over 0.004 icon units inside the edge. The
marks are drawn in the face's own square and mapped onto it, so they lie flat in the face.

### The window (controls and text)

| What | Hex |
|---|---|
| Primary button / hover | `#3A7BEA` / `#4C8DFF` |
| Plain button / hover | `#2B303B` / `#363C49` |
| Stop button / hover | `#6E262B` / `#8E2F35` |
| Disabled button, its text | `#23262E`, `#5D6575` |
| Button text | `#E6E8EE` |
| Choice chips: off / hover / on, on-text, off-text | `#252932` / `#2F3441` / `#34405A`, `#9CC2FF`, `#AEB6C4` |
| List row: selected / hover | `#2D3546` / `#232832` |
| Separators (1 px lines) | `#2A2F3A` |
| Text: title, strong | `#FFFFFF` |
| Text: names in lists (built / not built) | `#C9D1D9` / `#8B949E` |
| Text: labels, paths, section heads | `#7D8697`, `#6E7787` |
| Text: hints, empty states, key help | `#5D6575` |
| Status: building (blinks with `#9A7A2A`) / running / failed | `#E3B341` / `#4CC38A` / `#FF7B72` |
| Log: text, error, warning, note, caret, command, ok, fail, info | `#C9D1D9`, `#FF7B72`, `#E3B341`, `#79C0FF`, `#56D364`, `#8FB8FF`, `#4CC38A`, `#FF7B72`, `#8B949E` |
| Log: highlighted row | `#1B2232` |

## The icon

`make_icon.py` draws the icon with the Python standard library only. Run it after any change:

```
python3 tools/launcher/make_icon.py
```

It writes three files:

- `launcher.icns`: 16 to 1024 px. `build.sh` puts it in the `.app` because it has the main
  file's name.
- `logo.h`: 128 px, drawn by the window.
- `launcher.png`: 256 px, to look at.

### Grid

The canvas is 1024 units. The body is a rounded square of 824 with corner radius 185.4, centred:
the macOS icon grid. Under it is a soft shadow 12 units lower, at 34%. A thin white rim, at 12%,
runs along the body's top edge.

All sizes below are in **icon units**: the canvas is 1 across and the centre is (0.5, 0.5). Radii
are measured from the centre.

### Layers, back to front

1. **Background.** DEEP in the middle, going to EDGE at the corners: `t = (r / 0.56)^0.8`.
2. **Vortex.** Spiral threads in angle θ and `ln r`, each a sharpened sine:
   - cyan: `(0.42 s1^4 + 0.2 s3^8)(0.6 + 0.4 s4)`
   - violet: `0.34 s2^5`
   - amber: `0.12 (s4 s1)^10`

   The waves are `s1 = sin(3θ + 7.5 ln r)`, `s2 = sin(5θ − 11 ln r + 1.7)`,
   `s3 = sin(11θ + 19 ln r + 0.6)` and `s4 = sin(2θ − 4 ln r + 2.4)`, each mapped to 0..1. They
   fade in from r 0.05 to 0.17 and out by 0.62.

   On top of the threads:
   - 36 faint rays of CORE, out to r 0.42.
   - GLOW out to r 0.36.
   - CORE out to r 0.2.
3. **Sparks.** A 56 × 56 grid. A cell has a spark with probability 0.4, from a hash of the cell.
   The spark has a core 0.0035 wide and a halo of 0.012, coloured between cyan and white. There
   are none inside r 0.15.
4. **Orbits.** Two ellipses with semi-axes 0.425 and 0.128, tilted ±28°. They are drawn as cyan
   lines 0.0016 thick with a glow. Each carries 3 bearings: a steel dot of radius 0.0075 with a
   white centre of 0.003.
5. **Fine scale.** 120 steel marks between r 0.255 and 0.265; every 10th starts at 0.247. A thin
   steel ring sits at r 0.2665.
6. **Toothed ring.** Brass, 60 teeth:
   - inner edge r 0.292, root 0.318, pitch circle 0.327, tooth height 0.019
   - teeth taper towards their tips, with rounded corners
   - 12 lightening holes of radius 0.0078 on r 0.305
   - a turned groove at r 0.2985
7. **Dial.** 60 brass marks from r 0.354 to 0.369; every 5th starts at 0.343 and is wider. Its
   ring is at r 0.3765.
8. **Two meshing gears**, upper right and lower left (−45° and 135°), point symmetric:
   - 12 teeth on pitch radius `0.327 × 12 / 60`, so they mesh tooth for tooth with the ring
   - hole 0.011, hub 0.024, rim 0.045, 5 spokes, a ring on the hub at 0.017
   - each gear's tooth points into a gap of the ring

   The ring's teeth are every 6°, so 45° falls between two.
9. **The cube.** Isometric and centred at (0.5, 0.5), with half-height 0.215. Its faces are drawn
   0.0036 inside their edges with corners rounded by 0.009, so a thin seam of light shows
   between them.

### Small sizes

At 16 and 32 px the detail would turn to noise. These sizes keep only the background, the glow
and a bigger cube: half-height 0.31, seams 0.012, no marks. They are drawn at 256 and averaged
down.

The `.icns` slots map as follows:

- 64 to 1024 px: averaged down from the 1024 render (premultiplied).
- Retina 16 pt (ic11): the simple 32.
- Retina 32 pt (ic12): the detailed 64.

**Other systems.** On Windows, write an `.ico` from the same renders. ICO entries can be PNG:
16, 24 and 32 from the simple version; 48, 64, 128 and 256 from the detailed one. Do not draw a
second icon by hand. `make_icon.py` writes it as `launcher.ico` (24 and 48 averaged down by area);
`launcher.rc` gives it to the exe and its window, and `build.ps1` in this folder builds
`ToughLauncher.exe`.

## The logo in the window

The window draws the icon from `logo.h`: 128 × 128, premultiplied RGBA, in base64. That way the
program needs no file beside it.

To use it:

1. Decode it once.
2. For each size needed, average it to that size. Each new pixel is the area-weighted mean of the
   source under it.
3. Convert to straight alpha, which sprites take.
4. Keep every size made. A sprite stays on the GPU, so a size is made once per screen scale.

| Where | Body size | Position |
|---|---|---|
| Top bar | 30 pt | body's left edge 14 pt from the window's, centred in the bar; the title 10 pt after it |
| "Engine not found" screen | 56 pt | centred, middle 112 pt above the window's middle; title and button below |

"Body" is the rounded square without its margin. The picture drawn is
`body × 1024 / 824` wide.

## The window's backdrop

`backdrop.c` holds all of it and uses only `tough.h`. **Take the file as it is** into a launcher
on another system. It draws the icon's machine big behind the window, with smoke across the whole
window, and lays panes of dark glass over it.

### Composition

Lengths are in **window heights** (H). An icon unit is 1.3 H.

- **Base.** A radial gradient from BG_IN to BG_OUT, centred on the machine:
  `t = sqrt(d / 1.15 H)`.
- **Smoke.** It drifts over the whole window, in sines warped by sines:
  ```
  q1 = sin(2.7X + 1.3 sin(2.1Y + 0.7))
  q2 = sin(3.9Y − 1.1 q1 + 1.6 sin(1.7X + 2.2))
  s1 = ½ + ½ sin(1.9X + 1.2Y + 1.8 q2)
  s2 = ½ + ½ sin(4.3X − 3.1Y + 1.5 q1 + 0.9)
  ```
  The colour goes from violet to cyan along `½ + ½ sin(1.1X − 0.8Y + 0.5)`. Its strength is
  `0.11 × (0.35 + 0.65 × closeness to the machine) × (0.7 s1^5 + 0.35 s2^9)`.
- **The machine.** These layers are the icon's, at the icon's sizes: vortex, rays, glow, orbits,
  fine scale, toothed ring, dial and two meshing gears.
  - The cube is **not** drawn here; the logo is in the top bar.
  - The vortex reaches further than on the icon: it fades out by r 0.75, not 0.62.
  - The machine's middle is at **(w/H − 0.36, 0.58)**, never left of 0.5. That puts it at the
    right, its far side past the window's edge.
  - Its gears are at **±141°**, on the side towards the window's middle. That angle falls in a
    gap of the ring, and each gear's tooth points at the ring's centre.
  - The machine is mixed in at **55%**, so it stays behind.
- **Sparks.** One cell every 0.021 H, the same hash rule as the icon. The core is 0.0016 H and
  the halo 0.006 H.

### Glass panes

The window's parts are not painted solid. They are panes of glass: a colour laid over the
backdrop at an alpha, with rounded corners where asked.

| Part | Colour | Alpha (of 255) | Corner radius |
|---|---|---|---|
| Top bar | `#0E121B` | 215 | 0 |
| Sidebar (project list) | `#0C0F17` | 205 | 0 |
| Main panel | `#080B12` | 110 | 0 |
| Log view | `#07090F` | 215 | 8 pt |
| Status bar | `#0C0F17` | 225 | 0 |
| Card on the "engine not found" screen | `#0A0D15` | 205 | 16 pt |

The 1 px separators (`#2A2F3A`) and all controls stay opaque, drawn after the backdrop as before.

### How it is drawn, and why this way

The backdrop is drawn on the CPU into a picture of the window's size. The panes are laid into a
second picture, and that one is drawn each frame with `gfx_blit`. This is the only way that looks
the same on the GPU and the CPU, for three reasons:

- A small mask stretched over a big rectangle on the GPU fades at its edges, because linear
  sampling reaches past the mask in the atlas.
- On the CPU, the same mask is sampled nearest.
- Sprites stay in the GPU atlas for good, so a window-sized one cannot be made again at each size.

The rest follows from that:

- **Threads.** The picture is drawn in bands, one per core, with `plat_thread_start`. A 2400 × 1560
  picture takes about 680 ms on one core and about 70 ms on 12.
- **First picture.** The first one is waited for, and so is any under `--shot`, so screenshots
  stay deterministic. After that, a new one is drawn once the window has kept its size for 8
  update steps.
- **Resizing.** While a new picture is drawn, the old one is laid with its right edge on the
  window's, so the machine stays in place.
- **Panes.** They are recorded in the layout pass (`update`). They are laid into the picture again
  only when they change or a new backdrop arrives.
- **Cost.** About 3 ms a frame on the GPU (the upload) and about 2.5 ms on the CPU, at
  2400 × 1560.

## The window's layout

Sizes are in points. `R(v)` turns points into pixels by the screen's scale.

- **Top bar**, 48 pt:
  - the logo, then "Tough Launcher" at 15 pt bold, then the engine's path at 12 pt
  - Refresh on the right, 28 pt high; before it the ADB update's button, which says how far it is while it
    goes on behind the window ("ADB update 69%"), then "ADB results"
- **Status bar**, 28 pt: a coloured dot, the state at 12 pt, the keys' help on the right at 11.5 pt
  when there is room. Work in the background follows the state: "APK: orbit-kite 45%, kingquiz 12% +2 waiting".
- **Sidebar.** Its width is `min(250 pt, 36% of the window)`.
  - section heads at 11 pt bold
  - an example's row 30 pt high at 13.5 pt; a game's row 50 pt high: its icon 36 x 36 pt, corners
    rounded by a fifth of its width (the largest square `icon*.png` in the game's `store/`,
    `store/google-play/`, `store/app-store/`, `assets/icon/`, `assets/`, `icon/`, `screens/` or own folder,
    else Android's `ic_launcher.png`; the engine's cube when it has none), the name at 13.5 pt and under it, at 11.5 pt in `#6E7787`, when it was played and for
    how long ("2 h ago · 23 min") or "Not played yet"; the selected or hovered row is a rounded rectangle,
    radius 6; a double click plays
  - the add-folder button at the bottom
- **Main panel**, padding 22 pt:
  - the project's name at 21 pt bold and its path at 12 pt
  - the action buttons, 34 pt high with radius 6: **Play** (primary, with a play mark; "Build and play"
    when the program is missing or older than its sources, and Play builds it first then), **Run as a
    device** (plain, with a phone's outline; "Device" when the row would not fit), build, stop
    (red, with a square mark), and **Log**, which shows the log in place of the picture (on: the chip
    colour)
  - target and renderer chips, radius 5
  - tool buttons on the right (Clear and Copy log only while the log shows)
  - for an example, the log view below; for a game, **its last frame** as large as fits at 16:9,
    in a 1 pt `#2A2F3A` frame, and under it at 12 pt in `#7D8697` "Last played: 2 h ago · 23 min ·
    Enter plays it". A game never played shows the cube faint on `#0B0F18` with "Not played yet".
  - **while it builds**, the picture darkened to 40% and over it a card, radius 10, `#0C1019`:
    "Building · 23 s / about 61 s" at 14 pt bold in the building colour, a 6 pt bar (its share of the
    last build's time, never past 97%; a light running back and forth when there is none), the log's
    last line in the monospace font. The whole log is one click away (Log).
  - **when the build failed**, the picture darkened and a card on `#160B0D`: "Build failed" in red,
    a plain sentence on what to do, and the first error in the monospace font: where (`main.c:5:28`, red)
    and under it what (the compiler's words after `error:`), so a long path cuts neither; a click opens
    the file at that line.
- **The last frame** is the game's own: the launcher starts it with `--lastframe=<file>` and the
  engine writes a 960-pixel-wide copy of its frame there every 10 s and on the way out (see
  `engine/core.c`). The file lives in the launcher's own folder (`shots/`), never in a game's. It is
  drawn at the size shown, averaged down or smoothly up, never stretched by the GPU.
- **Keys**: Enter plays the selected game (building first if it must), D opens the device list, B builds, R runs, L shows the
  log, Esc stops; ↑ ↓ choose. On opening, the game played last is selected, so Enter alone plays it.
- **Log view**: a monospace font at 12.5 pt, line height 1.55 × the font size, padding 12 pt.
- **Fonts:**
  - macOS: San Francisco (`SFNS.ttf`) at weight 640 for bold, and `SFNSMono.ttf` (or Menlo) for
    the log.
  - On Windows, use Segoe UI (bold at the same weight if the font is variable) and Cascadia Mono
    or Consolas.

## The device list

"Run as a device" opens it in a **window of its own**: the launcher started again with `--pick-device`,
880 × 600 at first. It has the same backdrop under the same glass, and its own layout:

- **Top bar**, 56 pt, pane as the main window's: the logo (30 pt), "Run as a device" at 15 pt bold, under it
  at 12 pt in `#7D8697` the game's name and "the phone or tablet it opens on"; **Cancel** on the right.
- **Held**: the label at 12.5 pt in `#7D8697` and two chips, Portrait and Landscape. It starts as the game's
  build script tells Android (`--orientation`), else as last time. Tab turns it.
- **The list**, padding 22 pt: "PHONES", then "TABLETS" (11 pt bold, `#7D8697`), and the devices in the
  engine's order (`tough_devices`), iPhone and Android mixed. A card is 136 pt wide at least (the row's
  width shared, at most 170), 144 pt high, 10 pt apart, radius 8: `#131720`, hovered `#232832`, the one Enter
  runs `#2D3546` with a 2 pt `#3A7BEA` ring. On it:
  - the device drawn to its shape, as large as fits 66 pt high, held as chosen: the body `#3A4252`, the
    screen `#162746` with a glint `#1C3156` across its upper third, the cutout `#05070C` (an island, a notch,
    a punch hole or a drop; on the left when sideways), the iPhone SE's button `#262C38`
  - the name at 12.5 pt (`#C9D1D9`; bold and white when chosen), its pixels as held at 11.5 pt in
    `#7D8697`, and "iOS" in `#79C0FF` or "Android" in `#4CC38A`, then "· 120 Hz" in `#6E7787`
  - only whole lines are drawn; the wheel moves a line at a time; a 4 pt bar `#2F3441` on the right says
    where in the list it is
- **Status bar**, 28 pt: the keys' help at 11.5 pt in `#5D6575`.
- A click on a card, or Enter, runs that device: the answer goes back in `device.txt` in the launcher's folder
  ("pick iphone-17-pro l") and the window closes. Esc or Cancel closes it without one.

## Making another launcher look the same

1. Take `backdrop.c` and `logo.h` as they are. Run `make_icon.py` to make the system's icon
   file, and add a writer for the system's format if it lacks one (for example `.ico`).
2. Call `backdrop_init()` once at start, and `backdrop_update()` at the start of every update
   step.
3. At the start of each layout pass, clear the pane list. Have each part of the window call
   `pane(...)` with the colour, alpha and radius from the table, instead of painting a solid
   rectangle.
4. Begin each drawing pass with `backdrop_draw()`: it blits the backdrop with its panes. Then
   draw the controls as before.
5. Draw the logo in the top bar and on the "engine not found" screen, at the sizes above.
6. Check it:
   - with `--shot`, on the GPU and with `--cpu`; the backdrop must match pixel for pixel
     (rounded corners of controls may differ by a few pixels, as they always have)
   - at a small and a large window size, and after resizing
   - every text in the table above must stay readable over the brightest part of the machine

## Things not to do

- Don't copy elements of an existing franchise: no TARDIS, no show logos, no title lettering.
  The vortex, clockwork and cube here are our own drawings.
- Don't make the backdrop brighter than it is. Text sits on it, and the machine is at 55%,
  under glass.
- Don't paint the window's parts solid over the backdrop. Use panes.
- Don't put the backdrop into a sprite, and don't draw it from a small stretched mask (see above).
- Don't add libraries or image files. Everything here is drawn in code with the engine.
