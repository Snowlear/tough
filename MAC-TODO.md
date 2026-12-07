# To do on the Mac: the store (Google Play purchases)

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

## Notes

- Google Play asks for Play Billing 8 or newer now; 9.1.0 is good for a long while. To move on:
  `python3 tools/play_billing.py X.Y.Z`, read the diff of `engine/android/billing.lock`, `.xml` and `.pro`,
  build `shop` again, commit.
- Repository rules: everything in English; no AI mentions in commits; keep `build.sh` and
  `build_android.sh` executable (100755).
