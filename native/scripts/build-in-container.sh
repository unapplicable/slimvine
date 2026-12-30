#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs inside the Debian stretch armel build container.
set -eu

TARGET=${1:-all}
shift || true

if ! command -v arm-linux-gnueabi-g++ >/dev/null 2>&1 ||
   ! command -v g++ >/dev/null 2>&1 ||
   ! command -v make >/dev/null 2>&1; then
    if [ -f /etc/apt/sources.list ]; then
        sed -i -e 's#deb.debian.org/debian#archive.debian.org/debian#g' \
            -e 's#security.debian.org/debian-security#archive.debian.org/debian-security#g' \
            /etc/apt/sources.list
        sed -i '/stretch-updates/d' /etc/apt/sources.list
    fi
    apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null 2>&1
    apt-get -o Acquire::Check-Valid-Until=false install -y -qq \
        gcc g++ make gcc-arm-linux-gnueabi g++-arm-linux-gnueabi >/dev/null 2>&1
fi

make -C /src OUT=/out "$@" "$TARGET"
