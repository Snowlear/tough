#!/usr/bin/env bash
# Feed a single Android install session. Report bytes written to ADB's input pipe.
set -eo pipefail
adb=$1
apk=$3
if command -v cygpath >/dev/null; then
    adb=$(cygpath -u "$adb")
    apk=$(cygpath -u "$apk")
fi
size=$(wc -c < "$apk")
((size > 0))
send_apk() {
    local sent=0 block=4194304
    while ((sent < size)); do
        dd bs=$block count=1 2>/dev/null || return 1
        sent=$((sent + block))
        ((sent <= size)) || sent=$size
        printf 'TOUGH_SENT %d\n' "$((sent * 100 / size))" >&2
    done
}
send_apk < "$apk" | "$adb" -s "$2" shell -T pm install -r --user current -S "$((size))"
