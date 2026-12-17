#!/bin/bash
# Build a Tough game for macOS (used only as a compiler: no libc of ours, no frameworks linked, no SDK headers;
# the program links libSystem and loads AppKit, Metal and AudioToolbox itself when it starts).
#   ./build.sh                                        -> build/macos-arm64/bounce3d   (this Mac's own CPU)
#   ./build.sh examples/city.c --run
#   ./build.sh examples/city.c --run -- --threads=1 --cpu
#   ./build.sh examples/glider.c --app                -> build/macos-arm64/glider.app
#   ./build.sh examples/city.c --target macos-x64     (Intel Macs; Apple silicon runs it under Rosetta)
#   ./build.sh examples/city.c --target macos-universal   (both in one program; needs lipo)
#   ./build.sh --all                                  -> every example for macos-arm64 and macos-x64
#   --cpu baseline                                    -> x86-64 builds for CPUs without AVX2
# A game that lives outside this repository passes its own main file and output folder:
#   ../tough/build.sh ~/games/mygame/src/main.c --out ~/games/mygame/build --name mygame --app
# --app makes a .app bundle: --icon file.icns gives it an icon (without it, a .icns named as the main file:
# main.c -> main.icns), --resources DIR copies the game's files into it (plat_read_file finds them there),
# --id com.you.game names it.
#   ./build.sh examples/bounce.c --target android     -> build/android/bounce.apk (see build_android.sh)
#   --define NAME=VALUE (or --define NAME, which is 1): -DNAME=VALUE for the engine's code and the game's, so a
#   build can switch a setting without its code being edited (--define ADS_REAL=1); given again for each name.
#   build_android.sh and build.ps1 (-Define NAME=VALUE) take the same.
# The compiler: the system's clang (xcode-select --install), else zig cc (brew install zig); --cc picks one.
set -e
root="$(cd "$(dirname "$0")" && pwd)"
# --target android: an APK or a Google Play bundle, made by build_android.sh (its --help says how)
prev=""
for a in "$@"; do
    [ "$a" = "--" ] && break
    if [ "$prev" = "--target" ] && [ "$a" = "android" ]; then exec "$root/build_android.sh" "$@"; fi
    prev="$a"
done
src="$root/examples/bounce3d.c"
target=""; cpu="modern"; out=""; name=""; app=0; run=0; all=0; cc=""; icon=""; res=""; bundle_id=""
run_args=(); defines=()
while [ $# -gt 0 ]; do
    case "$1" in
        --target) target="$2"; shift 2 ;;
        --cpu) cpu="$2"; shift 2 ;;
        --out) out="$2"; shift 2 ;;
        --name) name="$2"; shift 2 ;;
        --cc) cc="$2"; shift 2 ;;
        --icon) icon="$2"; shift 2 ;;
        --resources) res="$2"; shift 2 ;;
        --id) bundle_id="$2"; shift 2 ;;
        --define)
            case "${2%%=*}" in ''|[0-9]*|*[!A-Za-z0-9_]*) echo "--define: '$2': NAME=VALUE, NAME a C name (letters, digits, _)" >&2; exit 1 ;; esac
            defines+=("-D$2"); shift 2 ;;
        --app) app=1; shift ;;
        --run) run=1; shift ;;
        --all) all=1; shift ;;
        --) shift; run_args=("$@"); break ;;
        -h|--help) sed -n '2,21p' "$0"; exit 0 ;;
        -*) echo "unknown option: $1" >&2; exit 1 ;;
        *) src="$1"; shift ;;
    esac
done
if [ -z "$target" ]; then
    case "$(uname -m)" in arm64|aarch64) target="macos-arm64" ;; *) target="macos-x64" ;; esac
fi

# the compiler: Apple's clang when the command line tools are there, else zig's
if [ -z "$cc" ]; then
    if xcode-select -p >/dev/null 2>&1 && command -v clang >/dev/null 2>&1; then cc="clang"
    elif command -v zig >/dev/null 2>&1; then cc="zig"
    else
        echo "no C compiler: install the command line tools (xcode-select --install) or zig (brew install zig)" >&2
        exit 1
    fi
fi

build_one() {   # $1 source, $2 target (macos-arm64 or macos-x64), $3 output file
    local s="$1" t="$2" o="$3" arch flags=()
    if [ "$t" = "macos-arm64" ]; then arch="arm64"; else arch="x86_64"; fi
    if [ "$cc" = "zig" ]; then
        if [ "$arch" = "arm64" ]; then flags=(-target aarch64-macos)
        else flags=(-target x86_64-macos "-mcpu=$([ "$cpu" = modern ] && echo x86_64_v3 || echo x86_64)"); fi
        set -- zig cc
    else
        if [ "$arch" = "arm64" ]; then flags=(-target arm64-apple-macos11)
        else flags=(-target x86_64-apple-macos10.13 "-march=$([ "$cpu" = modern ] && echo x86-64-v3 || echo x86-64)"); fi
        set -- "$cc"
    fi
    mkdir -p "$(dirname "$o")"
    # the store, the ads, the network, the local network and Play Games (store.c, store_try.c, ads.c, ads_try.c,
    # net.c, net_macos.c, lan_macos.c, cloud.c, cloud_try.c) in an archive: the linker takes each only into a game
    # that calls store_*, ads_*, net_*, lan_*, or cloud_* and achievement_*
    local tmp f parts=()
    tmp="$(mktemp -d)"
    for f in store store_try ads ads_try net net_macos lan_macos textin_none cloud cloud_try; do
        "$@" -O3 -std=c11 -ffreestanding -nostdlib -fno-stack-protector -fno-builtin \
            -Wall -Wextra -Wno-unused-parameter -I "$root/engine" "${flags[@]}" ${defines[@]+"${defines[@]}"} -c "$root/engine/$f.c" -o "$tmp/$f.o"
        parts+=("$tmp/$f.o")
    done
    if [ "$cc" = "zig" ]; then zig ar rcs "$tmp/parts.a" "${parts[@]}"
    else ar rcs "$tmp/parts.a" "${parts[@]}"; fi
    "$@" -O3 -std=c11 -ffreestanding -nostdlib -fno-stack-protector -fno-builtin \
        -Wall -Wextra -Wno-unused-parameter -I "$root/engine" "${flags[@]}" ${defines[@]+"${defines[@]}"} \
        "$root/engine/base.c" "$root/engine/core.c" "$root/engine/gfx.c" "$root/engine/g3d.c" \
        "$root/engine/phys.c" "$root/engine/text.c" "$root/engine/audio.c" "$root/engine/intro.c" \
        "$root/engine/platform_macos.c" "$root/engine/gpu_metal.c" "$s" "$tmp/parts.a" \
        -lSystem -Wl,-dead_strip -o "$o"
    rm -rf "$tmp"
}

# one program for a target; universal: both CPUs in one file
build_target() {   # $1 source, $2 target, $3 output file
    if [ "$2" = "macos-universal" ]; then
        build_one "$1" macos-arm64 "$3.arm64"
        build_one "$1" macos-x64 "$3.x86_64"
        lipo -create "$3.arm64" "$3.x86_64" -output "$3"
        rm -f "$3.arm64" "$3.x86_64"
    else
        build_one "$1" "$2" "$3"
    fi
}

# a .app: the program in Contents/MacOS, the game's files in Contents/Resources
make_app() {   # $1 the program, $2 its name, $3 the .app, $4 its icon (or nothing)
    local exe="$1" n="$2" a="$3" ic="$4" ident="$bundle_id" icon_key=""
    [ -z "$ident" ] && ident="org.tough.$(echo "$n" | tr -c 'A-Za-z0-9.\n' '-')"
    rm -rf "$a"
    mkdir -p "$a/Contents/MacOS" "$a/Contents/Resources"
    mv "$exe" "$a/Contents/MacOS/$n"
    if [ -n "$ic" ]; then
        cp "$ic" "$a/Contents/Resources/icon.icns"
        icon_key="<key>CFBundleIconFile</key><string>icon</string>"
    fi
    [ -n "$res" ] && cp -R "$res"/. "$a/Contents/Resources/"
    cat > "$a/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>$n</string>
  <key>CFBundleDisplayName</key><string>$n</string>
  <key>CFBundleExecutable</key><string>$n</string>
  <key>CFBundleIdentifier</key><string>$ident</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>NSHighResolutionCapable</key><true/>
  $icon_key
</dict>
</plist>
EOF
    if command -v codesign >/dev/null 2>&1; then codesign --force --sign - "$a" >/dev/null 2>&1 || true; fi   # ad hoc: runs on this Mac
    touch "$a"                                       # the Finder and the Dock look at its icon again
}

build() {   # $1 source, $2 target; prints what it made
    local s="$1" t="$2" n dir o
    case "$s" in /*) ;; *) s="$(pwd)/$s" ;; esac
    n="${name:-$(basename "$s" .c)}"
    dir="${out:-$root/build}/$t"
    o="$dir/$n"
    build_target "$s" "$t" "$o"
    if [ "$app" = 1 ]; then
        local ic="$icon"
        [ -z "$ic" ] && [ -f "${s%.c}.icns" ] && ic="${s%.c}.icns"
        make_app "$o" "$n" "$dir/$n.app" "$ic"
        o="$dir/$n.app/Contents/MacOS/$n"
    fi
    printf '%-16s %s  (%s bytes)\n' "$t" "${o%/Contents/MacOS/*}" "$(stat -f %z "$o")" >&2
    built="$o"
}

if [ "$all" = 1 ]; then
    for t in macos-arm64 macos-x64; do
        for f in "$root"/examples/*.c; do build "$f" "$t"; done
    done
    exit 0
fi
build "$src" "$target"
if [ "$run" = 1 ]; then exec "$built" ${run_args[@]+"${run_args[@]}"}; fi
