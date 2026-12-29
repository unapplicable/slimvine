#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Verify exported entry points and the maximum glibc symbol version.
set -eu
OUT=${1:-../work/native}
OBJDUMP=${OBJDUMP:-arm-linux-gnueabi-objdump}

fail=0
for file in slimvine-wv.so slimvine-pr.so slimvine-wv-probe slimvine-pr-probe; do
    if [ ! -s "$OUT/$file" ]; then
        echo "missing artifact: $OUT/$file" >&2
        fail=1
    fi
done

for plugin in slimvine-wv.so slimvine-pr.so; do
    if ! "$OBJDUMP" -T "$OUT/$plugin" | grep -q ' atl_drm_provider_get$'; then
        echo "$plugin does not export atl_drm_provider_get" >&2
        fail=1
    fi
    versions=$("$OBJDUMP" -T "$OUT/$plugin" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tr '\n' ' ')
    printf '%s glibc: %s\n' "$plugin" "$versions"
    if printf '%s\n' "$versions" | tr ' ' '\n' | awk '
        /^GLIBC_/ {
            v=$0; sub(/^GLIBC_/, "", v); split(v, a, ".");
            if (a[1]+0 > 2 || (a[1]+0 == 2 && a[2]+0 > 24)) bad=1
        }
        END { exit bad ? 0 : 1 }'; then
        echo "$plugin requires a glibc newer than 2.24" >&2
        fail=1
    fi
done

for probe in slimvine-wv-probe slimvine-pr-probe; do
    versions=$("$OBJDUMP" -T "$OUT/$probe" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tr '\n' ' ')
    printf '%s glibc: %s\n' "$probe" "$versions"
    if printf '%s\n' "$versions" | tr ' ' '\n' | awk '
        /^GLIBC_/ {
            v=$0; sub(/^GLIBC_/, "", v); split(v, a, ".");
            if (a[1]+0 > 2 || (a[1]+0 == 2 && a[2]+0 > 24)) bad=1
        }
        END { exit bad ? 0 : 1 }'; then
        echo "$probe requires a glibc newer than 2.24" >&2
        fail=1
    fi
done

exit "$fail"
