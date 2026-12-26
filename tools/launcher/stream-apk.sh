#!/usr/bin/env bash
# Copy the APK to the device, reporting the bytes written to ADB's input pipe, and install the copy.
# The bytes go through exec-in: on Windows "adb shell" reads its input as text and stops at the first 0x1A.
set -eo pipefail
adb=$1
serial=$2
apk=$3
if command -v cygpath >/dev/null; then
    adb=$(cygpath -u "$adb")
    apk=$(cygpath -u "$apk")
fi
size=$(($(wc -c < "$apk")))
((size > 0))
copy=/data/local/tmp/tough-launcher-$$.apk
# MSYS2_ARG_CONV_EXCL: Git Bash would turn the device's path into a Windows one.
device() { MSYS2_ARG_CONV_EXCL='*' "$adb" -s "$serial" "$@"; }
trap 'device shell "rm -f $copy" </dev/null >/dev/null 2>&1 || :' EXIT
send_apk() {
    local sent=0 block=4194304
    while ((sent < size)); do
        dd bs=$block count=1 2>/dev/null || return 1
        sent=$((sent + block))
        ((sent <= size)) || sent=$size
        printf 'TOUGH_SENT %d\n' "$((sent * 100 / size))" >&2
    done
}
send_apk < "$apk" | device exec-in "cat > $copy"
# exec-in ends when all is sent, which can be a moment before the device has written it.
for ((try = 0; try < 40; try++)); do
    got=$(device shell "stat -c %s $copy" </dev/null | tr -d '\r')
    [ "$got" != "$size" ] || break
    sleep 0.25
done
if [ "$got" != "$size" ]; then
    echo "The device received ${got:-0} of $size bytes" >&2
    exit 1
fi
device shell "pm install -r --user current $copy" </dev/null
