#!/usr/bin/env bash
# Launcher entry point for Git Bash. Keep native paths out of the colon-separated PATH.
set -e
export SHELLOPTS
export TOUGH="$(cygpath -u "$1")"
src="$(cygpath -u "$2")"
out="$(cygpath -u "$3")"
name="$4"
if [ -n "$JAVA_HOME" ]; then
    export JAVA_HOME="$(cygpath -u "$JAVA_HOME")"
elif [ -x "$LOCALAPPDATA/Android/jdk/bin/javac" ]; then
    export JAVA_HOME="$(cygpath -u "$LOCALAPPDATA/Android/jdk")"
fi
for var in ANDROID_HOME ANDROID_SDK_ROOT ANDROID_NDK_HOME ANDROID_NDK_ROOT LOCALAPPDATA; do
    if [ -n "${!var}" ]; then export "$var=$(cygpath -u "${!var}")"; fi
done

args=(--apk --out "$out" --name "$name")
if [ "${6:-}" = --tough-version ]; then args+=(--tough-version); fi
if [ "$5" = project ] && [ -f ./build.sh ]; then
    # Some projects document a positional Android command instead of --target.
    if grep -Eq '^[[:space:]]*#[[:space:]]*(bash[[:space:]]+)?(\./)?build\.sh[[:space:]]+android([[:space:]]|$)' ./build.sh; then
        exec bash ./build.sh android "${args[@]}"
    fi
    exec bash ./build.sh --target android "${args[@]}"
fi
exec bash "$TOUGH/build.sh" "$src" --target android "${args[@]}"
