# Building

One script builds a game for every system, from one machine. It compiles the engine and the game together
each time (a second or two), so there is nothing to install into, no project file and no makefile.

- [The idea](#the-idea)
- [On Windows: build.ps1](#on-windows-buildps1)
- [On a Mac: build.sh](#on-a-mac-buildsh)
- [Linux and Raspberry Pi](#linux-and-raspberry-pi)
- [Android](#android)
- [A game in its own folder](#a-game-in-its-own-folder)
- [The Tough Launcher](#the-tough-launcher)

## The idea

The compiler is used **only as a compiler**: `-nostdlib -ffreestanding`, no C library, no headers but
`tough.h`. On Windows that compiler is the one inside [Zig](https://ziglang.org), which also
cross-compiles to every other target; on a Mac it is the system's clang.

| Target | Made on | With |
|---|---|---|
| `windows-x64`, `windows-arm64` | Windows | `build.ps1` |
| `linux-x64`, `linux-arm64` (Raspberry Pi) | Windows | `build.ps1 -Target ...` |
| `macos-arm64`, `macos-x64`, `macos-universal` | a Mac | `build.sh` (from Windows: `build.ps1 -Target macos-arm64`, not yet tested) |
| `android` (APK, Google Play bundle) | a Mac, Linux, Windows (Git's bash) | `build.sh --target android` |

Output goes to `build/<target>/`.

## On Windows: build.ps1

```powershell
winget install zig.zig
```

```powershell
.\build.ps1 examples\city.c -Run
```

```powershell
.\build.ps1 examples\city.c -Run -RunArgs "--threads=1", "--cpu"
```

```powershell
.\build.ps1 examples\city.c -Target linux-arm64
```

```powershell
.\build.ps1 -All
```

| Option | Meaning |
|---|---|
| `-Target` | `windows-x64` (default), `windows-arm64`, `linux-x64`, `linux-arm64`, `macos-arm64`, `macos-x64` |
| `-Cpu baseline` | x86-64 builds for CPUs older than 2013 (no AVX2). The default, `modern`, needs AVX2 |
| `-OutDir`, `-Name` | Where the program goes and what it is called |
| `-Run`, `-RunArgs` | Start it after building, with these arguments |
| `-Define NAME=VALUE` | `-DNAME=VALUE` for the engine's code and the game's (`NAME` alone: `1`), so a build switches a setting without its code being edited. Several: `-Define ADS_REAL=1,LEVEL=3` |
| `-WinExtra file.rc` | Added to Windows builds only: a `.rc` whose `ICON 1` becomes the exe's and the window's icon |
| `-All` | Every example for every target |

ARM64 builds use NEON, which every 64-bit ARM CPU has.

## On a Mac: build.sh

For an offscreen screenshot, run the built program with `--shot --headless --window=1280x720 --nosound`.
This skips AppKit and uses offscreen Metal when available. Add `--gdi` to force the CPU renderer.
Use `--wav=mix.wav` to capture audio alongside the screenshot.

```bash
xcode-select --install
```

```bash
./build.sh examples/city.c --run
```

```bash
./build.sh examples/city.c --run -- --threads=1 --cpu
```

```bash
./build.sh examples/glider.c --app
```

| Option | Meaning |
|---|---|
| `--target` | `macos-arm64`, `macos-x64` (Intel; Apple silicon runs it under Rosetta), `macos-universal` (both in one program), `android` |
| `--cpu baseline` | x86-64 builds for CPUs without AVX2 |
| `--out`, `--name` | Where the program goes and what it is called |
| `--run`, `-- ARGS` | Start it after building; what follows `--` goes to the game |
| `--app` | A `.app` bundle, signed for this Mac. With it: `--icon file.icns` (or a `.icns` named as the main file), `--resources DIR` (the game's files, found by `plat_read_file`), `--id com.you.game` |
| `--define NAME=VALUE` | `-DNAME=VALUE` for the engine's code and the game's (`NAME` alone: `1`); once for each name. The Android build takes it too |
| `--cc clang` / `--cc zig` | Which compiler. Default: the system's clang, else Zig's |
| `--all` | Every example for both CPUs |

The program links only `libSystem`; AppKit, Metal and the sound system are loaded when it starts.

## Linux and Raspberry Pi

```powershell
.\build.ps1 examples\city.c -Target linux-x64
```

The Linux build needs no X11 or Wayland: it runs from a plain text console and switches the console to
graphics mode itself. It needs read access to `/dev/fb0` and `/dev/input` (the `video` and `input` groups,
or `sudo`). It builds; it has not been tried on real hardware yet.

## Android

```bash
./build.sh examples/bounce.c --target android --install
```

`--target android` hands over to `build_android.sh`. Everything about it (the tools, signing, Google Play,
televisions) is in [android.md](android.md).

## A game in its own folder

The engine compiles one C file next to its own. A game kept anywhere else passes its main file, an output
folder and a name:

```powershell
..\tough\build.ps1 C:\games\mygame\src\main.c -OutDir C:\games\mygame\build -Name mygame -Run
```

```bash
../tough/build.sh src/main.c --out build --name mygame --app
```

On Windows give `build.ps1` full paths: it reads a relative path from the engine's folder, not from where
you are. `build.sh` and the Android build read them from where you are.

Most games keep a two-line `build.ps1` / `build.sh` of their own that calls the engine's with these
options, so the whole team builds the same way.

Two parts of the engine are linked **only into a game that calls them**: the [store](store.md) (`store_*`)
and [ads](ads.md) (`ads_*`). The scripts build both into an archive and the linker takes what the game's
code asks for. A game that uses neither is not a byte bigger for them.

## The Tough Launcher

A window for the examples and the games on the machine: build, run and stop them with a click (or Enter /
B / R / Esc), the compiler's and the game's output beside them, errors in red, warnings in yellow. A click
on an error opens the file at that line in VS Code (or Cursor; otherwise the default text editor). It is a
Tough program itself.

On a Mac:

```bash
./build.sh tools/launcher/launcher.c --app --name "Tough Launcher"
```

```bash
open "build/macos-arm64/Tough Launcher.app"
```

On Windows:

```powershell
.\tools\launcher\build.ps1
```

```powershell
.\tools\launcher\build.ps1 -Install C:\Tools\Tough
```

The first leaves `ToughLauncher.exe` in `build\windows-x64\`; `-Install` also copies it to a folder that
stays, for a shortcut.

It finds the engine it was built from, its examples, and the games around it: a folder whose `src/main.c`
calls `tough_run`, up to two folders away from the engine's. Others are added with its **+** button. A game
is built with this engine's script into its own `build/` folder and runs from its own folder, so its files
are found. The target, the renderer (GPU, CPU, no GPU) and a `.app` bundle are chosen in the window.

**Install via ADB** lists connected Android devices with USB debugging authorized. Install Android SDK
Platform-Tools and accept the debugging prompt on each phone. **Refresh** scans again and selects all
ready devices. Click individual rows or use **All**, **None** and **Invert**. **Install selected** uses
`adb -s SERIAL install -r` for each selection and continues after a failure. Check the project log for details.
**Download APK** saves a copy to a folder of your choice, even without a connected phone.
**Build APK** runs a debug build without installing it. No phone is required. The result is
`build/android/<project-name>.apk`. On Windows the launcher runs Git Bash with the project's
`build.sh --target android` (or `build.sh android` when documented by the script). For examples
and projects without a build script it uses the engine's build script. The log shows compiler errors.

The build runs in the background, at a lower priority: the button shows how far it is, the status bar lists all
that are under way, and everything else goes on (play, build another game, start the next APK). Up to four APKs
(a third of the processor's threads) are built at the same time, the rest wait their turn; **Stop** ends the
selected game's. Two builds of one game share its `build/` folder, so **Build** and **Play** pressed during its
Android build start right after it. An install can be left to go on with **Continue in background**.

On macOS, installing and downloading also rebuild the APK. On Windows they use the existing file.
Click **Build APK** after changing the game. If the file is missing, the launcher shows the expected
path and checks standard locations for Git Bash, the JDK, Android SDK Platform, Build-Tools and NDK.
A prebuilt APK does not require those build tools.

**Update ADB games** asks the phones first. It reads each listed game's package and version code from its
build script (nothing is compiled; engine examples are left out) and looks them up for the active Android
user on every online ADB device, including wireless devices and emulators. Only a game whose exact package
is there with a lower `versionCode` is built, once, and updated in place. The projects are read together, several
games are built at once, and each phone gets a game as soon as its APK is ready, while the others are still being
built. **Continue in background** (or Esc) gives the window back; the button in the top bar shows how far the
update is and opens its list again. **Cancel** ends it. The same or a newer version
is neither built nor installed: increment the version code to distribute a new build. A game that is not on
the device says so, with an **Install** button beside it that builds and installs that game there. The batch
never uninstalls apps or clears data. Its toast counts updates, current or newer installs, missing games,
skips (including offline or unauthorized devices and incompatible signatures), and errors. See individual
game logs for details.

For manual installation, an update normally keeps app data. If Android reports a signing key mismatch and identifies the package,
the launcher asks separately for that device before removing the old app and retrying once. Removal
erases local app data for all users on that device, even if the new install fails. Cancel to keep the
old app and sign the update with the original key. Other installation failures never trigger removal.

**Run as a device** (or D) opens a list of phones and tablets in a window of its own: the most played on,
iPhone and Android mixed, each drawn to its shape with its cutout, held upright or sideways (as the game's
build script tells Android with `--orientation`, else as last time). A click runs the game as if on that
device: built for the launcher's own CPU, started with the engine's `--device=` (see
[Getting started](getting-started.md)), so it opens at the device's resolution, its window of the device's
shape, the mouse a finger, the frame rate the device's screen's.

Started outside an engine's folder on Windows, it finds the engine it was last pointed at
(`%APPDATA%\Tough Launcher\launcher.txt`). Its look is described in
[tools/launcher/DESIGN.md](../tools/launcher/DESIGN.md).
