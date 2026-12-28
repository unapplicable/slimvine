#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/work/native}
mkdir -p "$OUT"
sudo -n nerdctl run --rm -v "$ROOT/native/atlvdec":/s:ro -v "$OUT":/o debian:stretch-slim sh -c '
set -e
sed -i -e "s#deb.debian.org/debian#archive.debian.org/debian#g" -e "s#security.debian.org/debian-security#archive.debian.org/debian-security#g" /etc/apt/sources.list
sed -i "/stretch-updates/d" /etc/apt/sources.list
apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1
apt-get -o Acquire::Check-Valid-Until=false install -y -qq gcc-arm-linux-gnueabi >/dev/null 2>&1
arm-linux-gnueabi-gcc -O2 -Wall -static-libgcc -rdynamic -march=armv7-a -mfpu=neon -mfloat-abi=softfp -mthumb -o /o/atlvdec /s/atlvdec.c /s/sf.c /s/acb.c /s/caps.c /s/ssguard.c -ldl -pthread
arm-linux-gnueabi-strip /o/atlvdec
arm-linux-gnueabi-objdump -T /o/atlvdec | grep -o "GLIBC_[0-9.]*" | sort -uV | tr "\n" " "; echo
'
ls -l "$OUT/atlvdec"
