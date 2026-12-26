#!/bin/bash
# Build a Tough game for Android: an APK to install, and an app bundle (.aab) for Google Play.
# build.sh hands over to this script for --target android, so a game's own build script works as it is:
#   ./build.sh examples/bounce.c --target android               -> build/android/bounce.apk (signed with a debug key)
#   ./build.sh examples/bounce.c --target android --install     ... and put it on the phone that is plugged in
#   ../tough/build.sh src/main.c --target android --out build --name mygame --id com.you.mygame \
#       --title "My Game" --resources assets --android-res android/res --version 1.2 --version-code 3 \
#       --aab --keystore ~/keys/upload.jks --key-alias upload   -> build/android/mygame.aab, for Google Play
#
#   --id com.you.game        the app's id (Google Play knows the game by it, for ever)
#   --title "My Game"        the name under the icon (default: --name)
#   --version 1.0            what players see;  --version-code N  a whole number, higher with each upload
#   --resources DIR          the game's files, packed in the APK (plat_read_file finds them)
#   --android-res DIR        Android resources; a mipmap named ic_launcher in it is the icon, and a drawable
#                            named banner (320 x 180 dp) makes it a Google TV / Android TV app as well
#   --orientation fullUser   or portrait, landscape, sensorLandscape, ... (the manifest's screenOrientation)
#   --abis arm64-v8a,armeabi-v7a,x86_64  the CPUs (default: all three; phones are arm64-v8a, the cheaper ones that run a
#                            32-bit Android armeabi-v7a, x86_64 is Chromebooks and emulators)
#   --apk / --aab            what to make (default: the APK; both may be given)
#   --keystore FILE --key-alias NAME    the key that signs it. The passwords are asked for, or read from
#                            $TOUGH_KS_PASS (and $TOUGH_KEY_PASS if the key has its own). Without a keystore the
#                            APK gets a debug key (fine for your own phone, refused by Google Play) and the
#                            bundle is left unsigned.
#   --min-sdk N              the oldest Android (default and lowest: 26, Android 8.0)
#   --define NAME=VALUE      -DNAME=VALUE for the engine's code and the game's (--define NAME alone: 1), so a build
#                            can switch a setting without its code being edited: --define ADS_REAL=1. Once for
#                            each name; build.sh and build.ps1 (-Define) take the same
#   --vibrate                the game buzzes the phone (plat_vibrate): the manifest asks for VIBRATE
#   --admob-id ID            the app's id in AdMob (ca-app-pub-...~...): needed by a game that shows ads, and
#                            only by it
#   --no-ad-id               a game with ads that must not read the phone's advertising id (one made for
#                            children alone): the manifest does not ask for it
#   --ad-sources LIST        other ad networks that bid for the game's ads through AdMob (mediation): applovin,
#                            unity, liftoff (once Vungle), mintegral, pangle, meta (Audience Network). The package
#                            gets each one's AdMob adapter and SDK (engine/android/ads/NAME.lock, written by
#                            tools/play_libs.py), nothing in the game's code changes: the networks are set up in
#                            AdMob, and added to the consent message's ad partners there
#   --ad-inspector           AdMob's ad inspector opens once the ads are on, to see on a test phone which network
#                            answered each ad: for testing only, never for Google Play
#   --games-id ID            the game's project id in Play Games Services (Play Console, Play Games Services,
#                            Configuration: a number): needed by a game that calls cloud_* or achievement_*, and
#                            only by it
#   --sidekick "SPEC"        where Play Games Sidekick's button sits over the game, and how long the player may
#                            put it away for: words of landscape=WHERE, portrait=WHERE and snooze=SECONDS (up to
#                            1800), WHERE being TOP_LEFT, TOP_RIGHT, MIDDLE_LEFT, MIDDLE_RIGHT, BOTTOM_LEFT,
#                            BOTTOM_RIGHT, or LEFT:N / RIGHT:N for that edge N% down. Sidekick itself is turned on
#                            in Play Console; without --sidekick it sits where Google puts it
#   A game whose code calls store_* (tough.h) sells through Google Play: the build adds Google Play Billing, its
#   permission and our class that talks to it. A game whose code calls ads_* shows ads: the build adds Google's
#   ads library (AdMob) and its consent form, their permissions and our class that talks to them. A game whose
#   code calls cloud_* or achievement_* keeps saves in the cloud and has achievements: the build adds Play Games
#   Services and our class that talks to it. Each way the added code is shrunk by R8 (NAME-mapping.txt beside
#   the APK; the bundle carries it). The libraries' files are named in engine/android/SET.lock (SET: billing,
#   ads, both - billing and ads - and each of those with -games, or games alone) and downloaded once into
#   ~/Android/billing (on a Mac ~/Library/Android/billing; $TOUGH_BILLING_CACHE). A game that calls none of
#   them gets none of it: no library, no class, no permission. A game whose code calls net_post sends over HTTPS
#   with the system's own java.net: the manifest asks for INTERNET, and nothing else is added. A game whose code
#   calls lan_open talks UDP on the local network: INTERNET, ACCESS_WIFI_STATE and CHANGE_WIFI_MULTICAST_STATE.
#
# The game draws on the phone's GPU (engine/gpu_gles.c: OpenGL ES 3.0, loaded when the game starts, so nothing
# more is linked) and on the CPU where there is none: the manifest says ES 3.0 is used, not that it is needed.
#
# Used only as tools, nothing of theirs ends up in the game but the packaging: the NDK's clang and linker
# (no headers, no libraries of its: the game links the system's libc and libandroid), the SDK's aapt2, d8,
# zipalign and apksigner, a JDK's javac; for a bundle, bundletool and the JDK's jarsigner. They are looked for in
# $ANDROID_NDK_HOME, $ANDROID_HOME, ~/Library/Android/sdk and a Unity editor's Android module; $BUNDLETOOL
# names bundletool's jar, $JAVA_HOME the JDK.
#
# On Windows the script runs in Git's bash (bash build.sh ... --target android). There the SDK is also looked
# for in %LOCALAPPDATA%\Android\Sdk and ~/Android/sdk, a JDK in ~/Android/jdk and bundletool's jar in
# ~/Android/bundletool, so nothing has to be set if they are unpacked there. Git's bash has no zip: the
# JDK's jar writes the archives instead.
set -e
set +u +o pipefail                                   # a caller's own, handed down when it exports SHELLOPTS (the launcher does)
root="$(cd "$(dirname "$0")" && pwd)"
src=""; out=""; name=""; app_id=""; title=""; version="1.0"; vcode="1"; res=""; ares=""; orient="fullUser"
abis="arm64-v8a,armeabi-v7a,x86_64"; want_apk=0; want_aab=0; keystore=""; alias=""; min_sdk=26; install=0; vibrate=""
defines=(); admob_id=""; ad_id=1; ad_sources=""; ad_inspector=""; games_id=""; sidekick=""; games_string=""
while [ $# -gt 0 ]; do
    case "$1" in
        --target) shift 2 ;;
        --out) out="$2"; shift 2 ;;
        --name) name="$2"; shift 2 ;;
        --id) app_id="$2"; shift 2 ;;
        --title) title="$2"; shift 2 ;;
        --version) version="$2"; shift 2 ;;
        --version-code) vcode="$2"; shift 2 ;;
        --tough-version) version_only=1; shift ;;
        --resources) res="$2"; shift 2 ;;
        --android-res) ares="$2"; shift 2 ;;
        --orientation) orient="$2"; shift 2 ;;
        --abis) abis="$2"; shift 2 ;;
        --keystore) keystore="$2"; shift 2 ;;
        --key-alias) alias="$2"; shift 2 ;;
        --min-sdk) min_sdk="$2"; shift 2 ;;
        --admob-id) admob_id="$2"; shift 2 ;;
        --define)
            case "${2%%=*}" in ''|[0-9]*|*[!A-Za-z0-9_]*) echo "--define: '$2': NAME=VALUE, NAME a C name (letters, digits, _)" >&2; exit 1 ;; esac
            defines+=("-D$2"); shift 2 ;;
        --games-id) games_id="$2"; shift 2 ;;
        --ad-sources) ad_sources="$2"; shift 2 ;;
        --ad-inspector) ad_inspector=1; shift ;;
        --sidekick) sidekick="$2"; shift 2 ;;
        --no-ad-id) ad_id=0; shift ;;
        --apk) want_apk=1; shift ;;
        --aab) want_aab=1; shift ;;
        --install) install=1; want_apk=1; shift ;;
        --vibrate) vibrate='<uses-permission android:name="android.permission.VIBRATE" />'; shift ;;
        --icon|--cpu|--cc) shift 2 ;;                 # the Mac build's
        --app|--run|--all) shift ;;
        --) break ;;
        -h|--help) sed -n '2,/^set -e$/p' "$0" | sed '$d'; exit 0 ;;
        -*) echo "unknown option: $1" >&2; exit 1 ;;
        *) src="$1"; shift ;;
    esac
done
[ -z "$src" ] && src="$root/examples/bounce.c"
# paths as given are from the folder the script was started in; the script changes folder as it packs, so the
# ones it uses there are made whole first (--out build)
whole() { case "$1" in /*|[A-Za-z]:[\\/]*) printf '%s' "$1" ;; *) printf '%s' "$(pwd)/$1" ;; esac; }
src="$(whole "$src")"
[ -n "$out" ] && out="$(whole "$out")"
[ -n "$res" ] && res="$(whole "$res")"
[ -n "$ares" ] && ares="$(whole "$ares")"
[ -n "$keystore" ] && keystore="$(whole "$keystore")"
[ -z "$name" ] && name="$(basename "$src" .c)"
[ -z "$title" ] && title="$name"
lib="$(echo "$name" | tr 'A-Z' 'a-z' | tr -c 'a-z0-9_\n' '_')"            # the library's name: libNAME.so
[ -z "$app_id" ] && app_id="org.tough.$lib"
[ "$want_apk" = 0 ] && [ "$want_aab" = 0 ] && want_apk=1
[ "$min_sdk" -lt 26 ] && { echo "--min-sdk: 26 is the lowest (sound is AAudio)" >&2; exit 1; }
case "$vcode" in ''|*[!0-9]*) echo "--version-code must be a whole number" >&2; exit 1 ;; esac
case "$app_id" in *.*) ;; *) echo "--id must look like com.you.game" >&2; exit 1 ;; esac
# TOUGH_VERSION_ONLY=1 in the environment asks the same of a game's own script that does not know the option
if [ "${version_only:-${TOUGH_VERSION_ONLY:-0}}" = 1 ]; then
    printf 'TOUGH_VERSION %s %s %s\n' "$app_id" "$vcode" "$version"
    exit 0
fi
dir="${out:-$root/build}/android"
work="$dir/$name.work"

# ---------------------------------------------------------------- the tools
newest() { ls -d "$@" 2>/dev/null | sort -V | tail -1; }
unity="$(newest /Applications/Unity/Hub/Editor/*/PlaybackEngines/AndroidPlayer)"
sdk=""
for d in "$ANDROID_HOME" "$ANDROID_SDK_ROOT" "$HOME/Library/Android/sdk" "$unity/SDK" "$HOME/Android/sdk" "$LOCALAPPDATA/Android/Sdk"; do
    [ -n "$d" ] && [ -d "$d/build-tools" ] && { sdk="$d"; break; }
done
ndk=""
for d in "$ANDROID_NDK_HOME" "$ANDROID_NDK_ROOT" "$(newest "$sdk"/ndk/*)" "$unity/NDK"; do
    [ -n "$d" ] && [ -d "$d/toolchains/llvm/prebuilt" ] && { ndk="$d"; break; }
done
[ -z "$sdk" ] && { echo "no Android SDK: install its command line tools and set ANDROID_HOME" >&2; exit 1; }
[ -z "$ndk" ] && { echo "no Android NDK: install one and set ANDROID_NDK_HOME" >&2; exit 1; }
bt="$(newest "$sdk"/build-tools/*)"
platform="$(newest "$sdk"/platforms/android-*)"
target_sdk="${platform##*android-}"
llvm="$(newest "$ndk"/toolchains/llvm/prebuilt/*)/bin"
[ -f "$platform/android.jar" ] || { echo "no Android platform in $sdk/platforms" >&2; exit 1; }
java_home="$JAVA_HOME"
[ -z "$java_home" ] && [ -x "$unity/OpenJDK/bin/java" ] && java_home="$unity/OpenJDK"
[ -z "$java_home" ] && java_home="$(/usr/libexec/java_home 2>/dev/null || true)"
[ -z "$java_home" ] && java_home="$(newest "$HOME"/Android/jdk/*)"
[ -x "$java_home/bin/java" ] || { echo "no JDK: install one and set JAVA_HOME" >&2; exit 1; }
export JAVA_HOME="$java_home" PATH="$java_home/bin:$PATH"

quick=(-XX:TieredStopAtLevel=1 -XX:+UseSerialGC)     # for Java programs that run a moment: less time spent on starting

# zip_add [-0] ARCHIVE FILES...: put files (folders whole) into an archive, made if it is not there; -0 stores
# them as they are. Where there is no zip program (Git's bash on Windows) the JDK's jar does the same.
zip_add() {
    local store="" ar mode
    [ "$1" = "-0" ] && { store=1; shift; }
    ar="$1"; shift
    if command -v zip >/dev/null 2>&1; then
        if [ -n "$store" ]; then zip -q -r -0 "$ar" "$@"; else zip -q -r "$ar" "$@"; fi
    else
        mode=--update; [ -f "$ar" ] || mode=--create
        jar "${quick[@]/#/-J}" $mode --file "$ar" --no-manifest ${store:+--no-compress} "$@"
    fi
}

# ---------------------------------------------------------------- the game: one library for each CPU
rm -rf "$work"
mkdir -p "$work/res/values"
# Everything is compiled at the same time, on as many cores as there are ($TOUGH_JOBS: fewer), one file a job. The
# engine's own files give the same objects for every game, so they are kept in build/cache ($TOUGH_CACHE: another
# folder, or none) under a name made of all that goes into them: a second build compiles only the game, if that.
units=(store store_play ads ads_admob net net_android lan_android textin_android cloud cloud_play)
core=(base core gfx g3d phys text audio intro platform_android gpu_gles)
abi_list=($(echo "$abis" | tr ',' ' '))
jobs="${TOUGH_JOBS:-}"
case "$jobs" in ''|0|*[!0-9]*) jobs="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)" ;; esac
hash_of() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
cache="${TOUGH_CACHE:-$root/build/cache}"
if [ "$cache" = none ] || ! mkdir -p "$cache" 2>/dev/null; then cache="$work/cache"; mkdir -p "$cache"; fi

# Per ABI: the objects not in the cache, the game, and the library. Six packaging milestones.
total_jobs=$((${#abi_list[@]} * 2 + 6))
jobs_done=0
progress() {
    if [ "$want_apk" = 1 ]; then
        printf 'TOUGH_PROGRESS %d %s\n' "$((100 * jobs_done / total_jobs))" "$1" >&2
        jobs_done=$((jobs_done + 1))
    fi
}
# start LABEL COMMAND...: in the background, once a core is free; finish: all of them ended, and the script too if
# one failed. What a job says comes in one piece when it ends.
running=0; started=0; pids=(); job_failed=""; engine_told=""
job() {
    local said="$work/log/$1" ok=0
    shift
    "$@" > "$said" 2>&1 || ok=1
    [ ! -s "$said" ] || cat "$said" >&2
    return $ok
}
one_ended() {
    if [ "${BASH_VERSINFO[0]}" -gt 4 ]; then wait -n || job_failed=1       # any of them
    else wait "${pids[0]}" || job_failed=1; pids=("${pids[@]:1}"); fi     # (a Mac's bash 3: the oldest)
    running=$((running - 1))
    progress "$phase"
    engine_ready
}
start() {
    while [ "$running" -ge "$jobs" ]; do one_ended; done
    [ -z "$job_failed" ] || finish
    started=$((started + 1))
    job "$started" "$@" &
    pids+=($!)
    running=$((running + 1))
}
finish() {
    while [ "$running" -gt 0 ]; do one_ended; done
    pids=()
    [ -z "$job_failed" ] || exit 1
}
# told once: another game's build started from here on finds the engine compiled (the launcher waits for it)
engine_objects=()
engine_ready() {
    local o
    [ -z "$engine_told" ] && [ -n "$engine_listed" ] && [ "$want_apk" = 1 ] || return 0
    for o in "${engine_objects[@]}"; do [ -f "$o" ] || return 0; done
    engine_told=1
    echo "TOUGH_ENGINE ready" >&2
}
flags_for() {                                         # ABI: the compiler's flags for it, and its helpers' library
    rt=()                                             # the compiler's own helpers, where a CPU needs them
    case "$1" in
        arm64-v8a) flags=(--target=aarch64-linux-android$min_sdk -mno-outline-atomics) ;;
        armeabi-v7a)                                  # a 32-bit Android: 64-bit division and the like are calls into the compiler's library
            flags=(--target=armv7a-linux-androideabi$min_sdk -mthumb -mfpu=neon)
            crt="$(newest "$ndk"/toolchains/llvm/prebuilt/*/lib/clang/*/lib/linux)"
            rt=("$crt/libclang_rt.builtins-arm-android.a" "$crt/arm/libunwind.a" -lm) ;;   # -lm: bionic's own maths, for the fminf the compiler makes of a float minimum here
        x86_64) flags=(--target=x86_64-linux-android$min_sdk -march=x86-64-v2) ;;     # what every Android x86-64 has
        *) echo "unknown ABI: $1 (arm64-v8a, armeabi-v7a, x86_64)" >&2; exit 1 ;;
    esac
    # Preserve source lines in the symbols archive. Strip them from the shipping copy below.
    common=(-O3 -gline-tables-only -std=c11 -ffreestanding -nostdlib -fno-stack-protector -fno-builtin -fPIC -fvisibility=hidden
            -Wall -Wextra -Wno-unused-parameter "${flags[@]}")
}
compile_engine() {                                    # NAME OBJECT: from the engine's folder, so that no path of this computer is in it
    cd "$root"
    "$llvm/clang" "${common[@]}" -fdebug-compilation-dir=tough -I engine ${engine_defines[@]+"${engine_defines[@]}"} \
        -c "engine/$1.c" -o "$2.$$.part" && mv -f "$2.$$.part" "$2"
}
# The game's object is kept too, with a list of every file that went into it and their hashes: it is used again as
# long as all of them are the same (new pictures, texts or a version number do not compile the game anew)
compile_game() {                                      # ABI KEPT: the cache's folder for it
    local abi="$1" kept="$2" o="$work/parts/$1/game.o" f list tmp
    tmp="$kept/$$"
    if [ -f "$kept/files" ] && hash_of -c --status "$kept/files" 2>/dev/null && cp "$kept/game.o" "$o"; then
        touch "$kept"
        return 0
    fi
    : > "$work/parts/$abi/began"
    "$llvm/clang" "${common[@]}" "-fdebug-prefix-map=$root=tough" "-fdebug-prefix-map=$(dirname "$src")=src" -I "$root/engine" \
        ${defines[@]+"${defines[@]}"} -MD -MT game -MF "$work/parts/$abi/game.d" -c "$src" -o "$o" || return 1
    list=()
    while IFS= read -r f; do
        [ -n "$f" ] || continue
        # changed while it was compiled, or not the same each time: not kept
        if [ ! -f "$f" ] || [ "$f" -nt "$work/parts/$abi/began" ]; then return 0; fi
        list+=("$f")
    done < <(tr -d '\r' < "$work/parts/$abi/game.d" | sed -e '1s/^game: *//' -e 's/ *\\$//' -e 's/^ *//' -e $'s/\\\\ /\001/g' | tr ' ' '\n' | tr '\001\\' ' /')
    [ ${#list[@]} -gt 0 ] || return 0
    ! grep -qE '__DATE__|__TIME__|__TIMESTAMP__|incbin|__has_include' "${list[@]}" || return 0
    # the object's own hash is in the list: one that belongs to another list is never taken
    mkdir -p "$kept" && cp "$o" "$tmp.o" && hash_of "${list[@]}" "$tmp.o" | sed "s|$tmp.o|$kept/game.o|" > "$tmp.files" &&
        mv -f "$tmp.o" "$kept/game.o" && mv -f "$tmp.files" "$kept/files"
    return 0
}
link_game() {                                         # ABI OBJECTS...: the library, and the copy without its symbols that ships
    local abi="$1"; shift
    # 16 KB pages: what Android 15's new phones use, and Google Play asks for
    "$llvm/clang" "${common[@]}" -shared "$@" ${rt[@]+"${rt[@]}"} \
        -Wl,-Bsymbolic -Wl,--no-undefined -Wl,-z,max-page-size=16384 -Wl,--build-id=sha1 \
        -Wl,-soname,"lib$lib.so" -landroid -lc -ldl -o "$work/symbols/$abi/lib$lib.so" &&
    "$llvm/llvm-strip" --strip-unneeded -o "$work/lib/$abi/lib$lib.so" "$work/symbols/$abi/lib$lib.so" &&
    printf '%-16s %s  (%s bytes)\n' "android $abi" "lib$lib.so" "$(wc -c < "$work/lib/$abi/lib$lib.so" | tr -d ' ')"
}

# The engine is compiled with the game's --define names it knows; one only the game knows changes nothing in it
engine_defines=()
for d in ${defines[@]+"${defines[@]}"}; do
    n="${d#-D}"; n="${n%%=*}"
    case "$n" in _*) engine_defines+=("$d") ;; *) ! grep -qw -- "$n" "$root"/engine/*.c "$root"/engine/*.h || engine_defines+=("$d") ;; esac
done
# The files compiled one by one have their own hash in their object's name; every other file of the engine (the
# headers, what is included) is in the folder's, with the flags and the compiler
sums="$(cd "$root/engine" && hash_of *.c *.h | tr -d '*\r')"
own=" ${core[*]} ${units[*]} "
shared=""; names=(); hashes=()
while read -r hash file; do
    case "$own" in
    *" ${file%.c} "*) case "$file" in *.c) names+=("${file%.c}"); hashes+=("${hash:0:20}"); continue ;; esac ;;
    esac
    shared="$shared$hash $file
"
done <<EOF
$sums
EOF
compiler="$("$llvm/clang" --version | tr -d '\r')"

mkdir -p "$work/log"
for abi in "${abi_list[@]}"; do flags_for "$abi"; mkdir -p "$work/lib/$abi" "$work/symbols/$abi" "$work/parts/$abi"; done
phase="C · $name"
engine_listed=""
for abi in "${abi_list[@]}"; do                       # the games first: the longest jobs
    flags_for "$abi"
    key="$(printf '%s\n' "$compiler" "${common[@]}" ${defines[@]+"${defines[@]}"} "$src" "$PWD" "$root" | hash_of | cut -c1-24)"
    start compile_game "$abi" "$cache/game-$key"
done
for abi in "${abi_list[@]}"; do
    flags_for "$abi"
    key="$(printf '%s\n' "$compiler" "${common[@]}" ${engine_defines[@]+"${engine_defines[@]}"} "$shared" | hash_of | cut -c1-24)"
    at="$cache/$abi-$key"
    mkdir -p "$at"
    touch "$at"                                       # used now: what nobody used for two weeks goes, below
    i=0
    while [ $i -lt ${#names[@]} ]; do
        o="$at/${names[$i]}-${hashes[$i]}.o"
        engine_objects+=("$o")
        [ -f "$o" ] || { total_jobs=$((total_jobs + 1)); start compile_engine "${names[$i]}" "$o"; }
        i=$((i + 1))
    done
done
engine_listed=1
engine_ready
finish
phase="lib$lib.so"
i=0
for abi in "${abi_list[@]}"; do
    flags_for "$abi"
    # the store, the ads, the network, the local network and Play Games as a library's members (--start-lib): the
    # linker takes each only into a game that calls store_*, ads_*, net_*, lan_*, or cloud_* and achievement_*
    parts=(); lazy=()
    for f in "${core[@]}" "${units[@]}"; do
        k=$i
        while [ "${names[$((k - i))]}" != "$f" ]; do k=$((k + 1)); done
        case " ${units[*]} " in *" $f "*) lazy+=("${engine_objects[$k]}") ;; *) parts+=("${engine_objects[$k]}") ;; esac
    done
    i=$((i + ${#names[@]}))
    start link_game "$abi" "${parts[@]}" "$work/parts/$abi/game.o" -Wl,--start-lib "${lazy[@]}" -Wl,--end-lib
done
finish
jobs_done=$((total_jobs - 6))
case "$cache" in "$work"/*) ;; *) find "$cache" -mindepth 1 -maxdepth 1 -type d -name '*-*' -mtime +14 -exec rm -rf {} + 2>/dev/null || : ;; esac

# ---------------------------------------------------------------- the activity: one empty class
progress "Android · Java"
# The system's NativeActivity does all the work; ours only gives the APK some code (classes.dex), because
# Google Play's automatic protection puts its checks into an app's code and refuses a bundle that has none.
mkdir -p "$work/java/org/tough" "$work/classes" "$work/dex"
cat > "$work/java/org/tough/ToughActivity.java" <<EOF
package org.tough;
public class ToughActivity extends android.app.NativeActivity {}
EOF

# ---------------------------------------------------------------- Google's libraries: for a game that sells, shows ads, or has Play Games
# Only when the game's code called store_*, ads_* or cloud_* did the linker take that part in; then, and only
# then, the package gets Google's library for it (Google Play takes payments only through Play Billing; AdMob's
# ads come only through Google's ads library, with its consent form; saves in the cloud and achievements only
# through Play Games Services), our class that talks to it (engine/android), the library's permissions and its
# part of the manifest. The libraries and what they need are named, with their SHA-256, in
# engine/android/SET.lock (tools/play_libs.py writes them): downloaded once into a cache, checked each time.
play=""; play_top=""; play_app=""; link_extra=(); has_store=""; has_ads=""; has_games=""; libs=""
syms="$("$llvm/llvm-nm" "$work/symbols/$abi/lib$lib.so" | tr -d '\r')"
# text typed with the system's keyboard: our small class that shows it, for a game that calls text_input_begin
text_java=()
if printf '%s\n' "$syms" | grep -Eq ' [tT] text_input_begin(_choices)?$'; then
    cp "$root/engine/android/ToughText.java" "$work/java/org/tough/"
    text_java=("$work/java/org/tough/ToughText.java")
    printf '%s %s\n' "android" "text input: the system's keyboard (org.tough.ToughText)" >&2
fi
printf '%s\n' "$syms" | grep -q ' [tT] store_start$' && { has_store=1; libs="billing"; }
printf '%s\n' "$syms" | grep -q ' [tT] ads_start$' && { has_ads=1; libs="${has_store:+both}"; libs="${libs:-ads}"; }
printf '%s\n' "$syms" | grep -q ' [tT] cloud_start$' && { has_games=1; libs="${libs:+$libs-}games"; }
if [ -z "$has_ads" ] && [ -n "$admob_id" ]; then
    echo "--admob-id: the game calls no ads_*, so it has no ads and the id is left out" >&2
fi
if [ -z "$has_ads" ] && { [ -n "$ad_sources" ] || [ -n "$ad_inspector" ]; }; then
    echo "--ad-sources, --ad-inspector: the game calls no ads_*, so it has no ads and they are left out" >&2
    ad_sources=""; ad_inspector=""
fi
# the ad networks, by our names (and the adapters' own: vungle, facebook), each once
sources=()
for s in $(echo "$ad_sources" | tr ',' ' '); do
    case "$s" in vungle) s=liftoff ;; facebook) s=meta ;; esac
    [ -f "$root/engine/android/ads/$s.lock" ] || { echo "--ad-sources: no network named $s ($(cd "$root/engine/android/ads" 2>/dev/null && ls *.lock 2>/dev/null | sed 's/\.lock$//' | tr '\n' ' ')); a new one is added to tools/play_libs.py" >&2; exit 1; }
    case " ${sources[*]} " in *" $s "*) ;; *) sources+=("$s") ;; esac
done
if [ -n "$ad_inspector" ] && [ "$want_aab" = 1 ]; then
    echo "--ad-inspector with --aab: the ad inspector is for a test phone; a bundle for Google Play is made without it" >&2
fi
if [ "${#sources[@]}" -gt 0 ] && [ "$ad_id" = 0 ]; then
    echo "--ad-sources with --no-ad-id: of these networks, only those certified for Google Play's Families program may show ads to children" >&2
fi
if [ -z "$has_games" ] && [ -n "$games_id" ]; then
    echo "--games-id: the game calls no cloud_* or achievement_*, so it has no Play Games and the id is left out" >&2
fi
if [ -n "$libs" ]; then
    if [ -n "$has_ads" ]; then
        case "$admob_id" in
        ca-app-pub-*~*) ;;
        '') echo "the game shows ads (it calls ads_start): --admob-id ca-app-pub-...~... is needed, the app's id in AdMob" >&2; exit 1 ;;
        *) echo "--admob-id must look like ca-app-pub-1234567890123456~1234567890 (the app's id, not a unit's)" >&2; exit 1 ;;
        esac
    fi
    if [ -n "$has_games" ]; then
        case "$games_id" in
        '') echo "the game has Play Games (it calls cloud_* or achievement_*): --games-id is needed, its project id in Play Games Services" >&2; exit 1 ;;
        *[!0-9]*) echo "--games-id must be the project id, a number (Play Console, Play Games Services, Configuration)" >&2; exit 1 ;;
        esac
    fi
    play="$work/play"
    lock="$root/engine/android/$libs.lock"
    [ -f "$lock" ] || { echo "engine/android/$libs.lock is not written yet: run  python tools/play_libs.py $libs  once (it pins Google's libraries; commit what it writes)" >&2; exit 1; }
    if [ "${#sources[@]}" -gt 0 ]; then
        # the networks' locks and the set's as one: each library (by its group and name) once, at the newest
        # version any of them names (Gradle's way: a network may need a newer one than the set has, and a set with
        # the store may have a newer one than the networks need; tools/play_libs.py saw that they agree), less
        # one a network's lock drops (its classes went into another); the oldest Android the newest any asks for
        mkdir -p "$work/play-lock"
        all="$work/play-lock/$libs.lock"
        for s in "${sources[@]}"; do printf '%s\n' "$root/engine/android/ads/$s.lock"; done |
            { cat; echo "$lock"; } | while read -r f; do tr -d '\r' < "$f"; done |
            awk 'function vcmp(a, b,   x, y, n, k, i) {         # 1.10 > 1.9; 1.0 > 1.0-rc01; 1.0.1 > 1.0
                     n = split(a, x, /[.-]/); k = split(b, y, /[.-]/)
                     for (i = 1; i <= (n > k ? n : k); i++) {
                         if (i > n) return y[i] ~ /^[0-9]+$/ ? -1 : 1
                         if (i > k) return x[i] ~ /^[0-9]+$/ ? 1 : -1
                         if (x[i] ~ /^[0-9]+$/ && y[i] ~ /^[0-9]+$/) { if (x[i] + 0 != y[i] + 0) return x[i] + 0 > y[i] + 0 ? 1 : -1 }
                         else if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1
                     }
                     return 0
                 }
                 $1 == "min-sdk" { if ($2 > m) m = $2; next } /^#/ || NF == 0 { next }
                 $1 == "drop" { drop[$2] = 1; next }
                 { ga = $3; sub("/[^/]*/[^/]*$", "", ga); v = $3; sub("/[^/]*$", "", v); sub(".*/", "", v)
                   if (!(ga in best)) { order[++c] = ga; best[ga] = $0; ver[ga] = v }
                   else if (vcmp(v, ver[ga]) > 0) { best[ga] = $0; ver[ga] = v } }
                 END { for (i = 1; i <= c; i++) if (!(order[i] in drop)) print best[order[i]]; print "min-sdk " m }' > "$all"
        lock="$all"
    fi
    need="$(tr -d '\r' < "$lock" | awk '$1 == "min-sdk" { print $2 }')"      # (a Windows checkout may have CRLF lines)
    [ "$min_sdk" -lt "$need" ] && { echo "--min-sdk: Google's libraries need $need" >&2; exit 1; }
    cache="$TOUGH_BILLING_CACHE"
    [ -z "$cache" ] && { if [ "$(uname -s)" = Darwin ]; then cache="$HOME/Library/Android/billing"; else cache="$HOME/Android/billing"; fi; }
    sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
    native() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else printf '%s' "$1"; fi; }   # a path for Java
    case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) sep=';' ;; *) sep=':' ;; esac
    rm -rf "$play"
    mkdir -p "$play/res"
    jars=(); packages=(); n=0
    while read -r hash repo path pkg; do
        case "$hash" in ''|'#'*|min-sdk|drop) continue ;; esac
        file="$cache/$path"
        if [ ! -f "$file" ] || [ "$(sha "$file")" != "$hash" ]; then
            case "$repo" in                           # (tools/play_libs.py's REPOS)
            google) url="https://dl.google.com/dl/android/maven2/$path" ;;
            mintegral) url="https://dl-maven-android.mintegral.com/repository/mbridge_android_sdk_oversea/$path" ;;
            pangle) url="https://artifact.bytedance.com/repository/pangle/$path" ;;
            *) url="https://repo1.maven.org/maven2/$path" ;;
            esac
            mkdir -p "$(dirname "$file")"
            curl -fsSL -o "$file.part" "$url" || { echo "cannot download $url" >&2; exit 1; }
            [ "$(sha "$file.part")" = "$hash" ] || { rm -f "$file.part"; echo "$url is not the file its lock names" >&2; exit 1; }
            mv "$file.part" "$file"
        fi
        n=$((n + 1))
        case "$path" in
        *.jar) jars+=("$(native "$file")") ;;
        *.aar)
            mkdir -p "$play/aar/$n"
            (cd "$play/aar/$n" && unzip -q -o "$file")
            [ -f "$play/aar/$n/classes.jar" ] && jars+=("$(native "$play/aar/$n/classes.jar")")
            for j in "$play/aar/$n"/libs/*.jar; do [ -f "$j" ] && jars+=("$(native "$j")"); done
            # a network's native code (tools/play_libs.py saw its 64-bit libraries laid out for 16 KB pages), for
            # the CPUs the game is built for
            if [ -d "$play/aar/$n/jni" ]; then
                for abi in $(echo "$abis" | tr ',' ' '); do
                    if ls "$play/aar/$n/jni/$abi"/*.so >/dev/null 2>&1; then
                        for so in "$play/aar/$n/jni/$abi"/*.so; do
                            [ -f "$work/lib/$abi/$(basename "$so")" ] && { echo "$path: its $(basename "$so") has the name of another library in the package" >&2; exit 1; }
                            cp "$so" "$work/lib/$abi/"
                        done
                    else
                        echo "$path has no native code for $abi: on those devices its network will not answer" >&2
                    fi
                done
            fi
            case "$pkg" in
            *:nores) packages+=("${pkg%:nores}") ;;
            -) ;;
            *) packages+=("$pkg")
               "$bt/aapt2" compile --dir "$play/aar/$n/res" -o "$play/res/$n.zip"
               link_extra+=(-R "$play/res/$n.zip") ;;
            esac ;;
        esac
    done < <(tr -d '\r' < "$lock")
    link_extra+=(--auto-add-overlay)
    # their part of the manifest, with the game's id
    part="$play/play.xml"
    if [ "${#sources[@]}" -gt 0 ]; then              # the set's part and the networks', joined
        parts_xml=()                                  # the networks' first: their newer libraries' entries win
        for s in "${sources[@]}"; do parts_xml+=("$(native "$root/engine/android/ads/$s.xml")"); done
        parts_xml+=("$(native "$root/engine/android/$libs.xml")")
        java "$(native "$root/tools/ManifestParts.java")" "$(native "$part")" "${parts_xml[@]}"
        tr -d '\r' < "$part" > "$part.new"; mv "$part.new" "$part"
    else
        tr -d '\r' < "$root/engine/android/$libs.xml" > "$part"
    fi
    # a game that must not read the advertising id does not ask for it
    [ "$ad_id" = 1 ] || { grep -v 'AD_ID"' "$part" > "$part.new"; mv "$part.new" "$part"; }
    # (after the header comment, which ends on its first line in a joined part: sed's 1,/re/ would look past it)
    play_top="$(printf '\n'; sed -n '/^<!-- application -->$/q;p' "$part" | awk 'f; /-->$/ && !f { f = 1 }' | sed "s/\${applicationId}/$app_id/g")"
    play_app="$(printf '\n'; sed '1,/^<!-- application -->$/d' "$part" | sed -e "s/\${applicationId}/$app_id/g" -e 's/^/    /')"
    play_java=(${text_java[@]+"${text_java[@]}"}); play_keep=""; source_pro=()
    [ ${#text_java[@]} -eq 0 ] || play_keep="-keep class org.tough.ToughText { *; }"
    for s in ${sources[@]+"${sources[@]}"}; do source_pro+=(--pg-conf "$root/engine/android/ads/$s.pro"); done
    if [ -n "$has_store" ]; then
        cp "$root/engine/android/ToughStore.java" "$work/java/org/tough/"
        play_java+=("$work/java/org/tough/ToughStore.java"); play_keep="$play_keep
-keep class org.tough.ToughStore { *; }"
        printf '%s %s\n' "android" "a store: Google Play Billing $(sed -n 's/.*billingclient.version" android:value="\([^"]*\)".*/\1/p' "$part")" >&2
    fi
    if [ -n "$has_ads" ]; then
        cp "$root/engine/android/ToughAds.java" "$work/java/org/tough/"
        play_java+=("$work/java/org/tough/ToughAds.java"); play_keep="$play_keep
-keep class org.tough.ToughAds { *; }"
        # the app's id in AdMob, which the ads library reads as it starts; nothing is measured before the player
        # has been asked (the library is started only after the form)
        play_app="$play_app
        <meta-data android:name=\"com.google.android.gms.ads.APPLICATION_ID\" android:value=\"$admob_id\" />
        <meta-data android:name=\"com.google.android.gms.ads.DELAY_APP_MEASUREMENT_INIT\" android:value=\"true\" />"
        [ -n "$ad_inspector" ] && play_app="$play_app
        <meta-data android:name=\"org.tough.AD_INSPECTOR\" android:value=\"true\" />"
        printf '%s %s\n' "android" "ads: Google Mobile Ads $(sed -n 's#.*/play-services-ads/\([^/]*\)/.*#\1#p' "$lock"), consent form $(sed -n 's#.*/user-messaging-platform/\([^/]*\)/.*#\1#p' "$lock")$([ "$ad_id" = 1 ] || echo ', no advertising id')" >&2
        for s in ${sources[@]+"${sources[@]}"}; do
            printf '%s %s\n' "android" "ads: $s through AdMob (adapter $(tr -d '\r' < "$root/engine/android/ads/$s.lock" | sed -n '1s/.* adapter \([^ ]*\) .*/\1/p'))" >&2
        done
        [ -z "$ad_inspector" ] || echo "android ads: the ad inspector opens once the ads are on (for testing, not for Google Play)" >&2
    fi
    if [ -n "$has_games" ]; then
        cp "$root/engine/android/ToughCloud.java" "$work/java/org/tough/"
        play_java+=("$work/java/org/tough/ToughCloud.java"); play_keep="$play_keep
-keep class org.tough.ToughCloud { *; }"
        # the game's project id, which Play Games reads as it starts: a string, else the manifest would make a number of it
        games_string="<string name=\"tough_games_id\" translatable=\"false\">$games_id</string>"
        play_app="$play_app
        <meta-data android:name=\"com.google.android.gms.games.APP_ID\" android:value=\"@string/tough_games_id\" />"
        printf '%s %s\n' "android" "Play Games: Play Games Services $(sed -n 's#.*/play-services-games-v2/\([^/]*\)/.*#\1#p' "$lock"), saves in the cloud and achievements" >&2
    fi
else       # the empty class alone (and the text input's, for a game that types)
    # the same for every such game: kept in the cache, as the engine's objects are
    java_files=("$work/java/org/tough/ToughActivity.java" ${text_java[@]+"${text_java[@]}"})
    key="$({ cat "${java_files[@]}"; printf '%s\n' "$min_sdk" "$platform" "$bt" "$java_home"; } | hash_of | cut -c1-24)"
    dex="$cache/dex-$key"
    if [ ! -f "$dex/classes.dex" ]; then
        javac "${quick[@]/#/-J}" --release 11 -nowarn -encoding UTF-8 -classpath "$platform/android.jar" -d "$work/classes" "${java_files[@]}"
        java "${quick[@]}" -cp "$bt/lib/d8.jar" com.android.tools.r8.D8 --release --min-api "$min_sdk" --lib "$platform/android.jar" \
            --output "$work/dex" "$work/classes"/org/tough/*.class    # the jar itself: the same on every system
        mkdir -p "$dex"
        cp "$work/dex/classes.dex" "$dex/classes.dex.$$.part"
        mv -f "$dex/classes.dex.$$.part" "$dex/classes.dex"
    else
        touch "$dex"
        cp "$dex/classes.dex" "$work/dex/"
    fi
fi

# ---------------------------------------------------------------- the network: a game that sends asks for INTERNET
progress "AndroidManifest.xml"
# (Google's libraries ask for it themselves)
net_use=""
if printf '%s\n' "$syms" | grep -Eq ' [tT] net_(post|get)$'; then
    case "$play_top" in
    *android.permission.INTERNET*) ;;
    *) net_use='<uses-permission android:name="android.permission.INTERNET" />' ;;
    esac
    printf '%s %s\n' "android" "a network: HTTPS requests, the INTERNET permission" >&2
fi
# the local network: a game that calls lan_open asks for INTERNET (sockets), ACCESS_WIFI_STATE and
# CHANGE_WIFI_MULTICAST_STATE (the Wi-Fi multicast lock, without which many phones drop broadcasts)
if printf '%s\n' "$syms" | grep -q ' [tT] lan_open$'; then
    case "$play_top$net_use" in
    *android.permission.INTERNET*) ;;
    *) net_use="$net_use"'<uses-permission android:name="android.permission.INTERNET" />' ;;
    esac
    net_use="$net_use"'
    <uses-permission android:name="android.permission.ACCESS_WIFI_STATE" />
    <uses-permission android:name="android.permission.CHANGE_WIFI_MULTICAST_STATE" />'
    printf '%s %s\n' "android" "a local network: UDP (lan_open), INTERNET, ACCESS_WIFI_STATE, CHANGE_WIFI_MULTICAST_STATE" >&2
fi

# ---------------------------------------------------------------- Play Games Sidekick: where its button sits
# Sidekick is Google Play's own button and panel over the game (achievements, rewards, tips), turned on in Play
# Console; no code of the game's. --sidekick only says where its button starts and how long it may be put away.
side_app=""
if [ -n "$sidekick" ]; then
    side=""
    for w in $(echo "$sidekick" | tr ',' ' '); do
        case "$w" in
        landscape=*|portrait=*)
            o="${w%%=*}"; at="${w#*=}"
            case "$at" in
            TOP_LEFT|TOP_RIGHT|MIDDLE_LEFT|MIDDLE_RIGHT|BOTTOM_LEFT|BOTTOM_RIGHT)
                side="$side
    <default-entrypoint-position orientation=\"$o\" value=\"$at\" />" ;;
            LEFT:*|RIGHT:*)
                pc="${at#*:}"
                case "$pc" in ''|*[!0-9]*) echo "--sidekick: $w: N in LEFT:N or RIGHT:N is a percent, 0 to 100" >&2; exit 1 ;; esac
                [ "$pc" -le 100 ] || { echo "--sidekick: $w: N in LEFT:N or RIGHT:N is a percent, 0 to 100" >&2; exit 1; }
                side="$side
    <default-entrypoint-position orientation=\"$o\" horizontal-position=\"${at%%:*}\" vertical-position-percent=\"$pc\" />" ;;
            *) echo "--sidekick: $w: TOP_LEFT, TOP_RIGHT, MIDDLE_LEFT, MIDDLE_RIGHT, BOTTOM_LEFT, BOTTOM_RIGHT, LEFT:N or RIGHT:N" >&2; exit 1 ;;
            esac ;;
        snooze=*)
            sn="${w#*=}"
            case "$sn" in ''|*[!0-9]*) echo "--sidekick: $w: seconds, up to 1800" >&2; exit 1 ;; esac
            [ "$sn" -le 1800 ] || { echo "--sidekick: $w: seconds, up to 1800 (Google takes no more)" >&2; exit 1; }
            side="$side
    <snooze duration_seconds=\"$sn\" />" ;;
        *) echo "--sidekick: $w: landscape=WHERE, portrait=WHERE or snooze=SECONDS" >&2; exit 1 ;;
        esac
    done
    side_app="
        <meta-data android:name=\"com.google.android.finsky.deku.OVERLAY_CONFIG\" android:resource=\"@xml/tough_sidekick\" />"
    printf '%s %s\n' "android" "Play Games Sidekick: its button placed ($(echo "$sidekick" | tr ',' ' '))" >&2
fi

# ---------------------------------------------------------------- the manifest and the resources
[ -n "$ares" ] && cp -R "$ares"/. "$work/res/"
if [ -n "$side_app" ]; then
    mkdir -p "$work/res/xml"
    printf '<?xml version="1.0" encoding="utf-8"?>\n<deku-config>%s\n</deku-config>\n' "$side" > "$work/res/xml/tough_sidekick.xml"
fi
icon=""
ls "$work"/res/mipmap*/ic_launcher.* >/dev/null 2>&1 && icon='android:icon="@mipmap/ic_launcher"'
ls "$work"/res/mipmap*/ic_launcher_round.* >/dev/null 2>&1 && icon="$icon android:roundIcon=\"@mipmap/ic_launcher_round\""
# a drawable named banner (320 x 180 dp) makes it a television app too: Google TV shows it on its home screen
tv_app=""; tv_feature=""; tv_launcher=""
if ls "$work"/res/drawable*/banner.* >/dev/null 2>&1; then
    tv_app='android:banner="@drawable/banner"'
    tv_feature='<uses-feature android:name="android.software.leanback" android:required="false" />
    <uses-feature android:name="android.hardware.gamepad" android:required="false" />'
    tv_launcher='<intent-filter>
                <action android:name="android.intent.action.MAIN" />
                <category android:name="android.intent.category.LEANBACK_LAUNCHER" />
            </intent-filter>'
fi
xml() { printf '%s' "$1" | sed -e 's/&/\&amp;/g' -e 's/</\&lt;/g' -e 's/>/\&gt;/g' -e 's/"/\&quot;/g' -e "s/'/\\\\'/g"; }
# black behind the first frame; the system's bars are hidden by the engine once it runs
cat > "$work/res/values/tough.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<resources>
    <string name="tough_title">$(xml "$title")</string>
    $games_string
    <style name="Tough" parent="@android:style/Theme.NoTitleBar.Fullscreen">
        <item name="android:windowBackground">@android:color/black</item>
    </style>
</resources>
EOF
# The activity is NativeActivity under our name (org.tough.ToughActivity): it loads the library. It keeps the activity
# through every change (turning, folding, a keyboard plugged in): the engine follows the window itself.
# The back key comes to the game as Esc (enableOnBackInvokedCallback false: the old way, as a key).
cat > "$work/AndroidManifest.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<manifest xmlns:android="http://schemas.android.com/apk/res/android"
    package="$app_id" android:versionCode="$vcode" android:versionName="$(xml "$version")">
    <uses-sdk android:minSdkVersion="$min_sdk" android:targetSdkVersion="$target_sdk" />
    <uses-feature android:name="android.hardware.touchscreen" android:required="false" />
    <uses-feature android:glEsVersion="0x00030000" android:required="false" />
    $tv_feature
    $vibrate$play_top
    $net_use
    <application android:label="@string/tough_title" $icon $tv_app android:hasCode="true" android:isGame="true"
        android:appCategory="game" android:allowBackup="true" android:extractNativeLibs="false"
        android:enableOnBackInvokedCallback="false" android:theme="@style/Tough">
        <activity android:name="org.tough.ToughActivity" android:exported="true" android:launchMode="singleTask"
            android:screenOrientation="$orient" android:resizeableActivity="true"
            android:configChanges="mcc|mnc|locale|touchscreen|keyboard|keyboardHidden|navigation|orientation|screenLayout|uiMode|screenSize|smallestScreenSize|density|layoutDirection|fontScale|colorMode|fontWeightAdjustment|grammaticalGender">
            <meta-data android:name="android.app.lib_name" android:value="$lib" />
            <intent-filter>
                <action android:name="android.intent.action.MAIN" />
                <category android:name="android.intent.category.LAUNCHER" />
            </intent-filter>
            $tv_launcher
        </activity>$play_app$side_app
    </application>
</manifest>
EOF
[ -n "$res" ] && { mkdir -p "$work/assets"; cp -R "$res"/. "$work/assets/"; find "$work/assets" -name .DS_Store -delete; }
find "$work/res" -name .DS_Store -delete
progress "Android · aapt2"
"$bt/aapt2" compile --dir "$work/res" -o "$work/res.zip"

# ---------------------------------------------------------------- Google's libraries' code: ours and theirs, shrunk
if [ -n "$play" ]; then
    # the resources linked once, for the R classes the libraries' code finds its resources by; every later link
    # keeps the same numbers (--stable-ids)
    "$bt/aapt2" link -o "$play/r.apk" -I "$platform/android.jar" --manifest "$work/AndroidManifest.xml" "$work/res.zip" \
        "${link_extra[@]}" --java "$play/gen" --extra-packages "$(IFS=:; echo "${packages[*]}")" \
        --proguard "$play/manifest.pro" --emit-ids "$play/ids.txt"
    link_extra+=(--stable-ids "$play/ids.txt")
    cp=""
    for j in "$(native "$platform/android.jar")" "${jars[@]}"; do cp="$cp${cp:+$sep}$j"; done
    srcs=("$work/java/org/tough/ToughActivity.java" "${play_java[@]}")
    while IFS= read -r f; do srcs+=("$f"); done < <(find "$play/gen" -name R.java)
    javac --release 11 -nowarn -XDsuppressNotes -encoding UTF-8 -classpath "$cp" -d "$work/classes" "${srcs[@]}"
    jar --create --file "$play/app.jar" -C "$work/classes" .
    # the engine's own classes: C calls them, and gives their native methods, by name. AndroidX's annotations are
    # only notes for the compiler and lint (Play Games' basement names ChecksSdkIntAtLeast, which the older
    # androidx.annotation its set has does not hold): none of them is needed when the game runs
    printf '%s\n%s\n%s\n' "$play_keep" "-dontwarn androidx.annotation.**" "-dontwarn android.support.annotation.**" > "$play/tough.pro"
    # a network's rules may keep InnerClasses alone (AppLovin's do), and R8 keeps the two only together; OkHttp
    # (Unity's, Liftoff's) names TLS providers it uses only where the app has them: OkHttp's README has R8 told so
    [ "${#sources[@]}" -eq 0 ] || printf '%s\n' "-keepattributes InnerClasses,EnclosingMethod" "-dontwarn org.bouncycastle.jsse.**" \
        "-dontwarn org.conscrypt.**" "-dontwarn org.openjsse.**" >> "$play/tough.pro"
    # R8 keeps only what is used, from our classes on, and puts it into dex; mapping.txt turns its short names in a
    # crash report back into the real ones (the bundle carries it to Google Play)
    mkdir -p "$play/dex" "$play/root"
    if ! java -cp "$bt/lib/d8.jar" com.android.tools.r8.R8 --release --min-api "$min_sdk" --lib "$platform/android.jar" \
        --output "$play/dex" --pg-conf "$root/engine/android/$libs.pro" "${source_pro[@]}" --pg-conf "$play/manifest.pro" \
        --pg-conf "$play/tough.pro" --pg-map-output "$play/mapping.txt" "$play/app.jar" "${jars[@]}" > "$play/r8.log" 2>&1; then
        cat "$play/r8.log" >&2
        exit 1
    fi
    cp "$play/dex"/classes*.dex "$work/dex/"
    # the libraries' version files go to the package's root, where Gradle puts them (Kotlin's descriptions and a
    # debugger's probe, which R8 also passes on, nothing reads)
    for f in "$play/dex"/*.properties; do [ -f "$f" ] && cp "$f" "$play/root/"; done
    cp "$play/mapping.txt" "$dir/$name-mapping.txt"
fi

# ---------------------------------------------------------------- the APK
if [ "$want_apk" = 1 ]; then
    progress "APK · link"
    "$bt/aapt2" link -o "$work/base.apk" -I "$platform/android.jar" --manifest "$work/AndroidManifest.xml" "$work/res.zip" "${link_extra[@]}"
    # libraries stored as they are, each at a 16 KB boundary: the system maps them straight from the APK
    cp "$work/dex"/classes*.dex "$work/"              # beside the assets: one run of the archiver for both
    (cd "$work" && zip_add -0 base.apk lib && if [ -d assets ]; then zip_add base.apk assets classes*.dex; else zip_add base.apk classes*.dex; fi)
    [ -z "$play" ] || [ -z "$(ls -A "$play/root")" ] || (cd "$play/root" && zip_add "$work/base.apk" .)
    progress "APK · zipalign"
    "$bt/zipalign" -f -P 16 4 "$work/base.apk" "$work/aligned.apk"
    progress "APK · apksigner"
    if [ -n "$keystore" ]; then
        sign=(--ks "$keystore")
        [ -n "$alias" ] && sign+=(--ks-key-alias "$alias")
        [ -n "$TOUGH_KS_PASS" ] && sign+=(--ks-pass env:TOUGH_KS_PASS)
        [ -n "$TOUGH_KEY_PASS" ] && sign+=(--key-pass env:TOUGH_KEY_PASS)
        signed="your key"
    else                                              # Android's usual debug key: made once, the same on every build
        dbg="$HOME/.android/debug.keystore"
        if [ ! -f "$dbg" ]; then
            mkdir -p "$HOME/.android"
            keytool -genkeypair -keystore "$dbg" -storepass android -keypass android -alias androiddebugkey \
                -keyalg RSA -keysize 2048 -validity 10950 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1
        fi
        sign=(--ks "$dbg" --ks-pass pass:android --key-pass pass:android --ks-key-alias androiddebugkey)
        signed="a debug key: for your own phone, not for Google Play"
    fi
    java "${quick[@]}" -jar "$bt/lib/apksigner.jar" sign "${sign[@]}" --out "$work/signed.apk" "$work/aligned.apk"   # the jar itself: the same on every system
    mv -f "$work/signed.apk" "$dir/$name.apk"         # whole or not at all: a build that is stopped leaves the last APK
    rm -f "$dir/$name.apk.idsig"
    printf 'TOUGH_APK %s %s %s.apk\n' "$app_id" "$vcode" "$name"
    printf '%-16s %s  (%s bytes, signed with %s)\n' "android" "$dir/$name.apk" "$(wc -c < "$dir/$name.apk" | tr -d ' ')" "$signed" >&2
    if [ "$install" = 1 ]; then
        "$sdk/platform-tools/adb" install -r "$dir/$name.apk"
        "$sdk/platform-tools/adb" shell am start -n "$app_id/org.tough.ToughActivity"
    fi
fi

# ---------------------------------------------------------------- the bundle, for Google Play
if [ "$want_aab" = 1 ]; then
    bundletool="$BUNDLETOOL"
    [ -z "$bundletool" ] && bundletool="$(newest "$unity"/Tools/bundletool-all-*.jar "$sdk"/bundletool*.jar "$HOME"/Android/bundletool/bundletool-all-*.jar)"
    [ -f "$bundletool" ] || { echo "no bundletool: download bundletool-all.jar (github.com/google/bundletool) and set BUNDLETOOL to it" >&2; exit 1; }
    "$bt/aapt2" link --proto-format -o "$work/proto.apk" -I "$platform/android.jar" --manifest "$work/AndroidManifest.xml" "$work/res.zip" "${link_extra[@]}"
    rm -rf "$work/module"
    mkdir -p "$work/module/manifest"
    (cd "$work/module" && { if command -v unzip >/dev/null; then unzip -q ../proto.apk; else jar --extract --file ../proto.apk; fi; } && mv AndroidManifest.xml manifest/ && cp -R ../lib lib && cp -R ../dex dex && { [ -z "$play" ] || cp -R "$play/root" root; } && { [ ! -d ../assets ] || cp -R ../assets assets; } && rm -f ../base.zip && zip_add ../base.zip .)
    rm -f "$dir/$name.aab"
    meta=()     # the shrunk names of Google's libraries, for Google Play's crash reports
    [ -n "$play" ] && meta=(--metadata-file="com.android.tools.build.obfuscation/proguard.map:$(native "$play/mapping.txt")")
    java -jar "$bundletool" build-bundle --modules="$work/base.zip" --output="$dir/$name.aab" "${meta[@]}"
    if [ -n "$keystore" ]; then
        sign=(-keystore "$keystore")
        [ -n "$TOUGH_KS_PASS" ] && sign+=(-storepass:env TOUGH_KS_PASS)
        [ -n "$TOUGH_KEY_PASS" ] && sign+=(-keypass:env TOUGH_KEY_PASS)
        [ -z "$alias" ] && { echo "--key-alias is needed to sign the bundle" >&2; exit 1; }
        jarsigner "${sign[@]}" -sigalg SHA256withRSA -digestalg SHA-256 "$dir/$name.aab" "$alias" >/dev/null
        signed="signed with your key"
    else
        signed="NOT signed: Google Play needs --keystore and --key-alias"
    fi
    # the libraries with their symbols, for Google Play's crash reports (App bundle explorer > Downloads > upload)
    (cd "$work/symbols" && rm -f "$dir/$name-symbols.zip" && zip_add "$dir/$name-symbols.zip" .)
    printf '%-16s %s  (%s bytes, version %s, code %s, %s)\n' "android" "$dir/$name.aab" "$(wc -c < "$dir/$name.aab" | tr -d ' ')" "$version" "$vcode" "$signed" >&2
fi
