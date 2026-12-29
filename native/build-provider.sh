#!/bin/sh
# Build the slimvine WebOS-ATL DRM provider plugin (armel softfp, glibc <= 2.24 compatible).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/work/native}
mkdir -p "$OUT"
sudo -n nerdctl run --rm -v "$ROOT/native":/s:ro -v "$OUT":/o debian:stretch-slim sh -c '
set -e
sed -i -e "s#deb.debian.org/debian#archive.debian.org/debian#g" -e "s#security.debian.org/debian-security#archive.debian.org/debian-security#g" /etc/apt/sources.list
sed -i "/stretch-updates/d" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1
apt-get -o Acquire::Check-Valid-Until=false install -y -qq gcc-arm-linux-gnueabi g++-arm-linux-gnueabi >/dev/null 2>&1
arm-linux-gnueabi-gcc -O2 -Wall -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -I/s/include -I/s/src -c /s/src/log.c -o /tmp/log.o
arm-linux-gnueabi-g++ -std=gnu++14 -O2 -Wall -fPIC -shared -static-libstdc++ -static-libgcc \
  -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -fno-stack-protector \
  -I/s/include -I/s/src -I/s/third_party/cdm \
  -o /o/libslimvine.so /s/src/cdm.cpp /s/src/slimvine_provider.cpp /tmp/log.o -ldl -pthread
arm-linux-gnueabi-strip /o/libslimvine.so
arm-linux-gnueabi-gcc -O2 -Wall -static-libgcc -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb \
  -I/s/include -o /o/slimvine-probe /s/src/slimvine_probe.c -ldl
arm-linux-gnueabi-strip /o/slimvine-probe
echo "libslimvine.so glibc symbols:"; arm-linux-gnueabi-objdump -T /o/libslimvine.so | grep -o "GLIBC_[0-9.]*" | sort -uV | tr "\n" " "; echo
echo "slimvine-probe glibc symbols:"; arm-linux-gnueabi-objdump -T /o/slimvine-probe | grep -o "GLIBC_[0-9.]*" | sort -uV | tr "\n" " "; echo
'
ls -l "$OUT/libslimvine.so" "$OUT/slimvine-probe"
