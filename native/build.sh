#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Build armel artifacts in a Debian stretch container.
# Usage: build.sh [OUT_DIR] [TARGET]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/work/native}
TARGET=${2:-everything}
mkdir -p "$OUT"

MAKE_ARGS="TESTS_DIR=/tests"
JAVA_MOUNT=
if [ "$TARGET" = "legacy-jni" ]; then
    JAVA_INC=${JAVA_INC:-}
    if [ -z "$JAVA_INC" ] || [ ! -f "$JAVA_INC/jni.h" ]; then
        for dir in /usr/lib/jvm/*/include "$HOME"/.sdkman/candidates/java/current/include; do
            if [ -f "$dir/jni.h" ]; then
                JAVA_INC=$dir
                break
            fi
        done
    fi
    [ -f "$JAVA_INC/jni.h" ] || { echo "jni.h not found (set JAVA_INC)" >&2; exit 1; }
    JAVA_MOUNT="-v $JAVA_INC:/jni:ro"
    MAKE_ARGS="JAVA_INC=/jni TESTS_DIR=/tests"
fi

ENGINE=${CONTAINER_ENGINE:-}
if [ -z "$ENGINE" ]; then
    for candidate in nerdctl docker; do
        if command -v "$candidate" >/dev/null 2>&1; then
            ENGINE=$candidate
            break
        fi
    done
fi
[ -n "$ENGINE" ] || { echo "no container engine (nerdctl/docker) found" >&2; exit 1; }

RUN=
if ! "$ENGINE" info >/dev/null 2>&1; then
    if command -v sudo >/dev/null 2>&1 && sudo -n "$ENGINE" info >/dev/null 2>&1; then
        RUN="sudo -n"
    else
        echo "$ENGINE is not accessible" >&2
        exit 1
    fi
fi

# shellcheck disable=SC2086
exec $RUN "$ENGINE" run --rm \
    -v "$ROOT/native:/src:ro" \
    -v "$ROOT/tests:/tests:ro" \
    -v "$OUT:/out" \
    $JAVA_MOUNT \
    -w /src \
    debian:stretch-slim sh /src/scripts/build-in-container.sh "$TARGET" $MAKE_ARGS
