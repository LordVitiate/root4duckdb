#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SOURCE_DIR="$PROJECT_DIR/examples/lhcb-run1-compat"
source "$PROJECT_DIR/.deps/build-env.sh"
ROOTCFG="${ROOT4DUCKDB_ROOT_CONFIG:-$(command -v root-config)}"
ROOTCLING="$("$ROOTCFG" --bindir)/rootcling"
OUT="${1:-/tmp/libLHCbPackedCompat.so}"
WORK="$(mktemp -d /tmp/lhcb-packed-compat.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$(dirname "$OUT")"
"$ROOTCLING" -f "$WORK/LHCbPackedCompatDict.cxx" -s "$OUT" -I"$SOURCE_DIR" "$SOURCE_DIR/LHCbPackedCompat.h" "$SOURCE_DIR/LHCbPackedCompatLinkDef.h"
"$CXX" -std=c++17 -O2 -fPIC -shared $("$ROOTCFG" --cflags) -I"$SOURCE_DIR" "$WORK/LHCbPackedCompatDict.cxx" -o "$OUT" $("$ROOTCFG" --libs)
printf '%s\n' "$OUT"
