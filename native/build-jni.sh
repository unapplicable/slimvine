#!/bin/sh
# Build libslimvine.so for the TV's 32-bit armel runtime (glibc 2.24-compatible symbols).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/work/native}
JAVA_INC=${JAVA_INC:-}
if [ -z "$JAVA_INC" ] || [ ! -f "$JAVA_INC/jni.h" ]; then
  for d in /usr/lib/jvm/*/include "$HOME"/.sdkman/candidates/java/current/include; do
    if [ -f "$d/jni.h" ]; then JAVA_INC=$d; break; fi
  done
fi
[ -f "$JAVA_INC/jni.h" ] || { echo "jni.h not found" >&2; exit 1; }
mkdir -p "$OUT"
sudo -n nerdctl run --rm -v "$ROOT/native":/s:ro -v "$OUT":/o -v "$JAVA_INC":/jni:ro debian:stretch-slim sh -c '
set -e
sed -i -e "s#deb.debian.org/debian#archive.debian.org/debian#g" -e "s#security.debian.org/debian-security#archive.debian.org/debian-security#g" /etc/apt/sources.list
sed -i "/stretch-updates/d" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1
apt-get -o Acquire::Check-Valid-Until=false install -y -qq g++-arm-linux-gnueabi >/dev/null 2>&1
arm-linux-gnueabi-gcc -O2 -Wall -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -I/s/src -c /s/src/log.c -o /tmp/log.o
arm-linux-gnueabi-g++ -std=gnu++14 -O2 -Wall -fPIC -shared -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb \
  -fno-stack-protector -I/s/src -I/s/third_party/cdm -I/jni -I/jni/linux \
  -o /o/libslimvine.so /s/src/cdm.cpp /s/src/slimvine_jni.cpp /tmp/log.o -ldl -pthread
arm-linux-gnueabi-strip /o/libslimvine.so
arm-linux-gnueabi-objdump -T /o/libslimvine.so | grep -oE "(GLIBC|GLIBCXX|CXXABI)_[0-9.]+" | sort -uV | tr "\n" " "; echo
'
ls -l "$OUT/libslimvine.so"
