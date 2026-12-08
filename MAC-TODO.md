# To do on the Mac and on a phone: the store and the ads

The store (`store_*` in `engine/tough.h`) was written and checked on Windows. These steps check what
Windows could not: the Mac's own build, the Android build run from macOS, and a real phone. Work through them
in order, fix what fails, and remove this file once everything here is done.

## What was checked on Windows

- `examples/bounce.c` (sells nothing): the Android manifest and `classes.dex` are byte for byte what they were
  before the store; the Windows exe differs only in its timestamps. The `.so` differs a little in code
  layout only, because `platform_android.c`'s `activity` pointer is now a global (`tough_android_activity`,
  so `store_play.c` can reach Java); it holds no store code or symbol.
- `examples/shop.c` (sells three things) for Android: APK (~0.9 MB) and AAB, with Google Play Billing 9.1.0,
  shrunk by R8; the AAB carries R8's mapping in `BUNDLE-METADATA`.
- The pretend shop (`--store-test`) on Windows, windowless: buying, `--store-answer=cancel|wait|fail`,
  `--store-reset`, kept-for-good products remembered across runs, used-up ones handed out once.
- `build.sh` with `--cc zig --target macos-arm64` from Windows: `bounce` links no store, `shop` does.
- Not checked anywhere: Apple's clang and `ar`; the Android build's store part on macOS; any real device.

## 1. The Mac's own build (Apple clang)

```sh
cd tough && git pull
./build.sh examples/bounce.c
./build.sh examples/shop.c
nm build/macos-*/bounce | grep -c store_      # 0: a game that sells nothing has none of it
nm build/macos-*/shop | grep store_start       # there
./build.sh examples/shop.c --run -- --store-test
```

In the window: click each of the three rows (or keys 1 / 2 / 3). Expected: "THE SHOP IS OPEN", prices
`$0.99`, NO MORE ADS and GOLD PASS turn OWNED (and the ad bar goes), 100 COINS adds 100 each time. Quit and run
it again: the owned two stay. Then `--store-test --store-answer=cancel` (NOT BOUGHT), `=fail`, `=wait`
(IT COMES ONCE PAID, then the coins 5 s later), `--store-test --store-reset` (nothing owned), and without
`--store-test` ("NO SHOP HERE").
Also build `--target macos-universal` and `--app` once each: `build_one` now makes the store's archive in a
`mktemp -d` folder per CPU (Apple's `ar` when the compiler is clang, `zig ar` with `--cc zig`).

## 2. The Android build, run on macOS

```sh
./build.sh examples/shop.c --target android --id org.tough.shop --aab
./build.sh examples/bounce.c --target android
```

The first `shop` build downloads 46 files (~8 MB) named in `engine/android/billing.lock` into
`~/Library/Android/billing`, checking each SHA-256 (`shasum -a 256` on the Mac). Expected lines: `android a store:
Google Play Billing 9.1.0`, the APK, the AAB, and `build/android/shop-mapping.txt`.
For `bounce`, check that nothing of the store got in:

```sh
unzip -l build/android/bounce.apk            # one small classes.dex (632 bytes), no *.properties at the root
$ANDROID_HOME/build-tools/*/aapt2 dump permissions build/android/bounce.apk   # no com.android.vending.BILLING
```

The store part of `build_android.sh` has Mac-specific paths that never ran: `uname -s` = Darwin picks the
cache folder, the classpath separator is `:`, there is no `cygpath` (`native` passes paths as they are),
`unzip` unpacks the AARs, and bash 3.2 must take `done < <(find ...)` and the empty `"${link_extra[@]}"`
arrays. Run the games' own `./build.sh --target android` too (Skyglow Blocks and the others sell nothing:
their packages must not change apart from the build number).

## 3. On a real phone (needs the owner's Play Console)

Purchases only work in a build Google Play knows. In a game that is to sell something:
1. Play Console: create the products with the ids the game passes to `store_start` (one-time products for
   STORE_ONCE / STORE_USES, a subscription with a base plan for STORE_SUB), and add the tester accounts under
   License testing.
2. Upload a signed AAB to the internal test track; install it on the phone from the testers' link.
3. Try: a purchase with the test card (OWNED); a "slow" test card (STORE_WAITING, then paid on its own); a
   used-up product bought twice (handed out once each); cancel; airplane mode at start (owned things stay:
   `store.dat` in the app's folder); uninstall and reinstall (owned things come back from Google Play); after
   three days the kept-for-good purchase must not be refunded (it is acknowledged).
4. Watch `adb logcat | grep -i -E "tough|billing|AndroidRuntime"` for crashes. The purchase sheet is Google's
   own activity over ours: after it closes the game must come back (`tough_interrupted`) on phones, tablets
   and a television.

## 4. Ads (AdMob and the consent form)

Ads (`ads_*` in `engine/tough.h`, [docs/ads.md](docs/ads.md)) were written on Windows after the store, the same
way: an archive the linker takes only into a game that calls `ads_start`, and Google's libraries added by
`build_android.sh` only then.

Checked on Windows:

- `examples/bounce.c` for Android: the APK is the same size as before the ads (414 247 bytes), one empty class,
  no permission, no `ads_` / `adnet_` symbol in the library.
- `examples/ads.c` for Android with Google's sample app id: APK (~2.9 MB) and AAB, Google Mobile Ads 25.5.0 and
  the consent form 4.0.0, shrunk by R8; every activity, service, provider and receiver the manifest names is
  in `classes.dex`; `org.tough.ToughAds` keeps its native and static methods. Without `--admob-id` the build
  stops with a message. A game with the store and ads together (`both.lock`) builds and `bundletool validate`
  takes its bundle; `--no-ad-id` leaves the two advertising id permissions out.
- The pretend ads (`--ads-test`, `--ads-answer=close|fail|none`) on Windows, windowless: state, ready, show,
  result, the strip's height.
- `build.sh --cc zig --target macos-arm64` from Windows: `ads` links the ads, `bounce` and `shop` do not.

**Not checked anywhere: a real ad on a real phone.** The Java half (`engine/android/ToughAds.java`) compiles
against the libraries and nothing more is known. Try, in this order:

```sh
./build.sh examples/ads.c --target android --admob-id ca-app-pub-3940256099942544~3347511713 --install
adb logcat -s tough Ads UserMessagingPlatform AndroidRuntime
```

1. The app starts and stays up (a wrong or missing AdMob id ends it at once; a missing class would too).
2. `tough: ads: on` in the log; "ADS ARE ON" on the screen; rows 1 and 2 turn READY.
3. Row 1: a full screen test ad; closed, the game comes back (`tough_interrupted`) and says CLOSED.
4. Row 2: a reward ad; watched to the end, 10 coins once; closed early, CLOSED and no coins.
5. Row 3: the strip at the bottom, then the top (the rows move down by its height), then away. Touches
   beside the strip still reach the game; touches on it open the ad; the back key is still the game's.
   Turn the phone: a strip of the new width. Check a phone with a notch: the strip clear of it.
6. The consent form: add `test-device=<the id from the log> test-europe` to `ads_start`'s options in
   `examples/ads.c`. The form shows at the start; row 4 opens it again afterwards.
7. Airplane mode at the first start (no ads, "ASKING THE PLAYER..."), then online and the game brought back
   to the front: ads come.
8. Leave the game for an hour with ads loaded: they are replaced (50 minutes), not shown stale.
9. A tablet and a television, if at hand.

What is most likely to need a fix on the phone: the strip. It is a `PopupWindow` over the game's window
(the game's window has no view tree to put an `AdView` in); its place, its notch offset and its touch flags
are written from the documentation, not from a screen.

The same steps on the Mac's own Android build (section 2's notes apply: `shasum`, `:` as the classpath
separator, bash 3.2).

## Notes

- Google Play asks for Play Billing 8 or newer now; 9.1.0 is good for a long while. To move on:
  `python3 tools/play_libs.py billing=X.Y.Z` (the tool now pins three sets: `billing`, `ads`, `both`), read the
  diff of `engine/android/billing.lock`, `.xml` and `.pro`, build `shop` again, commit.
- Repository rules: everything in English; no AI mentions in commits; keep `build.sh` and
  `build_android.sh` executable (100755).
