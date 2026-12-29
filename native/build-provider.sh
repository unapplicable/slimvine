#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Compatibility wrapper: builds the split provider plugins/probes/bundles.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
exec sh "$ROOT/native/build.sh" "${1:-$ROOT/work/native}" all
