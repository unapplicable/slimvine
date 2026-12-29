#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Legacy prototype JNI bridge (libslimvine-jni.so).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
exec sh "$ROOT/native/build.sh" "${1:-$ROOT/work/native}" legacy-jni
