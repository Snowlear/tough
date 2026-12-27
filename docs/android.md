# Android: phones, tablets, Google TV, Google Play

`--target android` turns a Tough game into an APK for your own phone, and with `--aab` into the bundle
Google Play takes. The same command works on a Mac, on Linux and on Windows (in Git's bash).

- [What you need](#what-you-need)
- [The first APK](#the-first-apk)
- [A real game: name, id, icon, files](#a-real-game-name-id-icon-files)
- [All the options](#all-the-options)
- [For Google Play: a signed bundle](#for-google-play-a-signed-bundle)
- [Tablets and televisions](#tablets-and-televisions)
- [What a game should know on Android](#what-a-game-should-know-on-android)
- [What is inside the package](#what-is-inside-the-package)
- [When a build fails](#when-a-build-fails)

## What you need

Only tools; nothing of theirs ends up in the game but the packaging.

| Tool | Used for | Where it is looked for |
|---|---|---|
| Android NDK | its clang, as a compiler only (no headers, no libraries of its) | `$ANDROID_NDK_HOME`, `<sdk>/ndk/*` |
| Android SDK: a platform, build-tools | `aapt2`, `d8`, `zipalign`, `apksigner` | `$ANDROID_HOME`, `~/Library/Android/sdk`, `~/Android/sdk`, `%LOCALAPPDATA%\Android\Sdk` |
| A JDK | `javac`, `jar`, `jarsigner`, `keytool` | `$JAVA_HOME`, `~/Android/jdk/*` |
| bundletool (for `--aab`) | builds the bundle | `$BUNDLETOOL`, `~/Android/bundletool/bundletool-all-*.jar` |

A Unity editor's Android module has them all and is found by itself. On Windows, unpack them under
`%USERPROFILE%\Android` (`sdk`, `jdk`, `bundletool`) and nothing needs to be set; the script runs in Git's
bash, where the JDK's `jar` stands in for `zip`.

## The first APK

```bash
./build.sh examples/bounce.c --target android
```

That leaves `build/android/bounce.apk`, signed with Android's debug key: fine for your own phone. With a
phone plugged in (USB debugging on):

```bash
./build.sh examples/bounce.c --target android --install
```

On Windows the same from PowerShell:

```powershell
bash build.sh examples/bounce.c --target android --install
```

## A real game: name, id, icon, files

```bash
../tough/build.sh src/main.c --target android --out build --name mygame --id com.you.mygame --title "My Game" --resources assets --android-res android/res --version 1.2 --version-code 3
```

- **`--id`** is the app's id. Google Play knows the game by it for ever, so choose it once.
- **`--version`** is what players see; **`--version-code`** is a whole number that must go up with every
  upload to Google Play.
- **`--resources DIR`** packs the game's files; `plat_read_file("levels/1.txt")` finds them.
- **`--android-res DIR`** holds Android resources. A mipmap named `ic_launcher` in it is the icon
  (`mipmap-xxxhdpi/ic_launcher.png` and so on; `ic_launcher_round` too if you have one).
- **`--out`** may be a folder relative to where you are (`--out build`).

## All the options

`./build_android.sh --help` prints the same list.

| Option | Meaning |
|---|---|
| `--name NAME` | The files' name (`NAME.apk`, `libNAME.so`). Default: the main file's |
| `--id com.you.game` | The app's id |
| `--title "My Game"` | The name under the icon. Default: `--name` |
| `--version 1.0` / `--version-code N` | What players see / the number Google Play counts |
| `--resources DIR` | The game's files, packed in the APK |
| `--android-res DIR` | Android resources: the icon, a television banner |
| `--orientation fullUser` | Or `portrait`, `landscape`, `sensorLandscape`, ... |
| `--abis arm64-v8a,x86_64` | The CPUs. Phones are `arm64-v8a`; `x86_64` is Chromebooks and emulators |
| `--apk` / `--aab` | What to make. Default: the APK; both may be given |
| `--keystore FILE --key-alias NAME` | The key that signs it |
| `--min-sdk N` | The oldest Android. Default and lowest: 26 (Android 8.0) |
| `--vibrate` | The game buzzes the phone (`plat_vibrate`): asks for the VIBRATE permission |
| `--admob-id ID` | The app's id in AdMob: for a game with [ads](ads.md), and only for it |
| `--no-ad-id` | A game with ads that must not read the advertising id |
| `--ad-sources applovin,unity,...` | Other ad networks bid for the game's ads through AdMob: [mediation](ads.md#other-networks-through-admob-mediation) |
| `--ad-inspector` | AdMob's ad inspector opens once the ads are on: for a test phone only |
| `--define NAME=VALUE` | `-DNAME=VALUE` for the engine's code and the game's (`NAME` alone: `1`), e.g. `--define ADS_REAL=1` for a release build |
| `--games-id ID` | The game's project id in Play Games Services: for a game with [Play Games](cloud.md) (`cloud_*`, `achievement_*`), and only for it |
| `--sidekick "SPEC"` | Where [Play Games Sidekick](cloud.md#sidekick)'s button sits, and how long it may be put away |
| `--install` | Put the APK on the phone that is plugged in, and start it |
| `--out DIR` | Where `android/` goes. Default: the engine's `build` |

## For Google Play: a signed bundle

Google Play wants an app bundle signed with your **upload key**. Make the key once and keep it and its
password safe; without them you cannot update the game.

```bash
keytool -genkeypair -keystore upload.jks -alias upload -keyalg RSA -keysize 2048 -validity 10000
```

```bash
./build.sh src/main.c --target android --name mygame --id com.you.mygame --version 1.0 --version-code 1 --aab --keystore upload.jks --key-alias upload
```

The passwords are asked for as it runs (or read from `$TOUGH_KS_PASS`, and `$TOUGH_KEY_PASS` if the key has
its own). Three files come out, in `build/android/`:

| File | What to do with it |
|---|---|
| `mygame.aab` | Upload it to a track in Play Console |
| `mygame-symbols.zip` | The libraries with their symbols. Upload it next to the bundle (App bundle explorer, Downloads) and Google Play's crash reports name the functions |
| `mygame-mapping.txt` | Only for a game with the [store](store.md) or [ads](ads.md): the shrunk Java names. The bundle already carries it |

Things Google Play asks for that the build already does: libraries laid out for 16 KB pages, the newest
target Android the installed SDK has, 64-bit code, and some code in the package (one empty class) so Play's
automatic protection has something to work on.

A new personal developer account must first run a closed test (12 testers for 14 days) before the game
may go public; an internal test needs no waiting and is the quick way to put a build on your own phone.

### A build that does not ask (Windows)

To let a script, or a helper working for you, make the signed bundle without the password being typed each
time, keep the password on the PC once:

```powershell
.\tools\keypass.ps1 -Keystore C:\Users\you\keys\upload.jks
```

It asks for the password without showing it, tries the keystore with it, and keeps it beside the keystore
in `upload.jks.pass`, encrypted by Windows for your account: another account or another PC cannot read it,
any program your account runs can. A build script then calls `& tools\keypass.ps1 -Keystore ... -Use` before
the build, which puts the password in `$TOUGH_KS_PASS` of that process only. `-Forget` removes it. If the
key ever leaks, Play Console can give the app a new upload key: the key Google signs with for players is
not this one.

### Sending the bundle to a testing track

`tools/play.py` uploads a bundle to a testing track through Google Play's publishing API. It needs Python
and nothing else. Production is refused on purpose: a release to everyone is made in Play Console.

```bash
python tools/play.py tracks --package com.you.mygame                                    # the app's tracks; nothing changes
python tools/play.py upload --package com.you.mygame --aab build/android/mygame.aab --track NAME --dry   # Google checks it; nothing is published
python tools/play.py upload --package com.you.mygame --aab build/android/mygame.aab --track NAME --notes notes.txt --name "1.0.2 (7)"
```

`--notes` is a file as Play Console takes it (`<en-US> text </en-US>`, one block a language, 500 characters
each). `--status draft` leaves the release in Play Console for you to send out; an app that has never been
published takes only drafts. A closed test's track has the name it was given in Play Console (`alpha` on
many apps); `tracks` shows the names.

`python tools/play.py listings --package com.you.mygame --file listing.txt` sends the store page's words
(title, short and full description, a language a block; the tool's first lines show the form), and only
the pages that differ from what Google Play has. For this the service account also needs the permission
to manage the store presence.

It signs in as a **service account**, which you make once:

1. In Google Cloud Console, in any project of yours, enable the **Google Play Android Developer API**.
2. There, under IAM and Admin, Service Accounts, create a service account (it needs no roles), then in its
   Keys tab add a key of type JSON. A `.json` file is downloaded: that file is the account's password.
   Keep it out of every repository, for example in `~/keys/play-service-account.json`, which is where the
   tool looks (or `--key FILE`, or `$TOUGH_PLAY_KEY`).
3. In Play Console, Users and permissions, invite the service account's e-mail address (it ends in
   `gserviceaccount.com`). Give it the app, and only what it needs: seeing the app's information and
   releasing to testing tracks. Leave releasing to production out.

The first bundle of an app, the testers of a track and everything about the store page are still done by
hand in Play Console. [runbooks/play-test-track.md](../runbooks/play-test-track.md) walks through all of
this click by click, and says which steps are a person's and which an agent may do.

## Tablets and televisions

The framebuffer follows the screen, so read `gfx_w` and `gfx_h` every frame and lay the game out from them;
`--orientation fullUser` lets the player turn the device.

A drawable named **`banner`** (320 x 180 dp, `drawable-xhdpi/banner.png`) among the Android resources makes
the same package a Google TV / Android TV app: Google TV shows that picture on its home screen. On a
television `tough_tv` is 1, the remote's d-pad and a gamepad's stick are the arrow keys, the centre button
is Enter and A is Space. A game that every screen of can be played with those keys alone is a television
game. (In Play Console the television form factor is switched on separately.)

## What a game should know on Android

- **Fingers** are `touch_count`, `touch_x`, `touch_y`, `touch_down`, `touch_hit`. The first finger is the
  mouse too, so a game made for the mouse plays as it is.
- **After focus loss**, held keys and fingers are released. Android key repeats and moves without
  a live contact cannot start a new press. The platform uses `input_touch_move` for positions,
  including historical samples. Other platforms can still use `input_touch` for both down and move.
- **Short local QA runs only.** Build with `--define TOUGH_QA_TIMEOUT_SECONDS=45` to request an exit after
  45 seconds (integer range 1–120). Only this test build has the timer and ignores `plat_keep_awake(1)`.
  It counts from the first Activity in the process, including sleep and waits for a surface. Input, reconnects
  and Activity replacement do not restart it. The next pump or startup check returns control to the game
  for its normal exit. A suspended process must run again. A blocked driver, lock or game callback can delay
  exit indefinitely. This timer provides no thermal protection. Omit it for releases. Existing packages are
  unchanged, and no Intent or launch argument can enable the timer in a regular build.
- **The back key** is Esc. `tough_esc_quits = 0` gives it to the game, for a pause menu.
- **Put aside** (home, a call, an ad, a purchase) the game waits, silent, and is told when it is back:
  `tough_interrupted`.
- **Saves** go to the app's own folder: `plat_beside_exe("save.dat")` names a file there.
- **Text**: Android has its own fonts under `/system/fonts`; Chinese, Japanese and Korean come from
  `NotoSansCJK-Regular.ttc` with `font_open_face` (see the [API tour](api.md#text)).
- **Larger text** can be detected on the game thread with `plat_large_text()` under
  `#ifdef TOUGH_LARGE_TEXT`. It returns 1 for an enlarged Android font preference and 0 by default.
  Pick a roomier layout with it. The result is cached until a configuration change, resume or new
  activity. A failed read keeps the last known value. This does not convert sp to pixels or expose
  game controls to a screen reader. See [Android font scaling](https://developer.android.com/about/versions/14/features#non-linear-font-scaling).
- **The language** of the phone: `plat_language()`.
- **Behind the camera**: `tough_under_cutout = 1` in `tough_main` gives the game the whole window, and
  `plat_safe_insets` says which strips to keep words and buttons out of. Android 15 and newer lay the window
  out there by themselves. For Android 9 to 14 put the engine's theme with one more line in the game's own
  resources, `res/values-v28/edge.xml` (`shortEdges`), and from Android 11 `res/values-v30/edge.xml` (`always`):

  ```xml
  <resources><style name="Tough" parent="@android:style/Theme.NoTitleBar.Fullscreen">
      <item name="android:windowBackground">@android:color/black</item>
      <item name="android:windowLayoutInDisplayCutoutMode">shortEdges</item>
  </style></resources>
  ```
- **The frame** is drawn by the phone's GPU (OpenGL ES 3.0 or newer), each game pixel a whole number of
  screen pixels, clear of the notch (all of the screen, for a game that sets `tough_under_cutout`: below).
  `tough_set_pixel_scale` chooses how fine. A phone without ES 3 is
  drawn by the CPU renderer as before; `tough_gpu_ready` says which, and `tough_gpu = 0` asks for the CPU.
- **What the phone's GPU leaves out**: HDR and bloom (`tough_hdr`, `tough_bloom`: the light is clipped at
  white), the light grid (each mesh takes its nearest lights instead), and the sea's reflections of the
  land (it mirrors the sky). The defaults are a phone's:
  `tough_msaa` 2, `tough_shadow_size` 1024, `tough_vsync` 1. `g3d_shadows(0)` and a render scale under
  100 are the two big savings on a slow phone.
- **The GPU renderer has not been tried on a real phone yet.** Its pictures were checked on a desktop
  OpenGL ES driver against the CPU renderer's.

## What is inside the package

The game is one library the system's own `NativeActivity` loads. It links only `libc` and `libandroid`,
which every Android has; sound is AAudio, loaded at run time; the few things only Java can do (hiding the
system's bars, asking where the notch is, buzzing) are called through the JNI table by hand.

```
AndroidManifest.xml     one activity: org.tough.ToughActivity (NativeActivity under our name)
classes.dex             that one empty class
lib/arm64-v8a/libNAME.so, lib/x86_64/libNAME.so
assets/                 --resources
res/, resources.arsc    --android-res, the title
```

No permission is asked for unless the game needs one (`--vibrate`; `INTERNET` for a game that calls
[`net_post`](net.md)). A game that calls `store_*` or `ads_*` also gets Google's library for it, and only then:
see [the store](store.md), [ads](ads.md) and [Play Games](cloud.md).

## When a build fails

| Message | What to do |
|---|---|
| `no Android SDK` / `no Android NDK` / `no JDK` | Install it, or set `ANDROID_HOME`, `ANDROID_NDK_HOME`, `JAVA_HOME` |
| `no bundletool` | Download `bundletool-all.jar` from github.com/google/bundletool and set `BUNDLETOOL` to it |
| `--key-alias is needed to sign the bundle` | Give the alias the key was made with |
| Play Console: "not signed" | The bundle was built without `--keystore`, or the password prompt was closed before it finished |
| `INSTALL_FAILED_USER_RESTRICTED` (Xiaomi and others) | Switch on "Install via USB" in the phone's developer options |
| `--admob-id ... is needed` | The game calls `ads_start`: see [ads](ads.md#building-for-android) |

## Wireless debugging in Tough Launcher

On Android 11 or newer, use the same trusted Wi-Fi network and enable
Developer options → Wireless debugging. Open **Install via ADB → Wi-Fi**.
Enter the phone IPv4 address and the connection port from the main wireless
screen. For first use, open **Pair device with pairing code** on the phone.
Keep it open, enter its separate pairing port and six digits, and press
**Pair and connect**. The code is passed to the local adb process as an
argument and is not saved in Launcher preferences or its log.

Already paired devices discovered by ADB appear next to USB devices.
If discovery fails, press **Connect** using the current address. The last
successful connection address is remembered in wireless.txt in the local
Launcher configuration directory. Android can change the port after a
restart or network change. Select only one transport per phone when both
USB and Wi-Fi appear. Use the phone's paired devices menu to revoke access.
