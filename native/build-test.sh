#!/bin/sh
# Build the standalone armel (softfp, glibc 2.24) Widevine probe with Debian stretch g++6.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/work/native}
mkdir -p "$OUT"
sudo -n nerdctl run --rm -v "$ROOT/native":/s:ro -v "$ROOT/tests":/t:ro -v "$OUT":/o debian:stretch-slim sh -c '
set -e
sed -i -e "s#deb.debian.org/debian#archive.debian.org/debian#g" -e "s#security.debian.org/debian-security#archive.debian.org/debian-security#g" /etc/apt/sources.list
sed -i "/stretch-updates/d" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1
apt-get -o Acquire::Check-Valid-Until=false install -y -qq g++-arm-linux-gnueabi >/dev/null 2>&1
arm-linux-gnueabi-gcc -O2 -Wall -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -I/s/src -c /s/src/log.c -o /tmp/log.o
arm-linux-gnueabi-g++ -std=gnu++14 -O2 -Wall -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb \
  -I/s/src -I/s/third_party/cdm -o /o/wvtest /s/src/cdm.cpp /t/wvtest.cpp /tmp/log.o -ldl -pthread
arm-linux-gnueabi-strip /o/wvtest
arm-linux-gnueabi-objdump -T /o/wvtest | grep -oE "(GLIBC|GLIBCXX|CXXABI)_[0-9.]+" | sort -uV | tr "\n" " "; echo
'
ls -l "$OUT/wvtest"
