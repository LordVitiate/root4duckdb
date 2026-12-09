#!/usr/bin/env bash
set -euo pipefail
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "$PROJECT_DIR/.deps/build-env.sh"
export LD_LIBRARY_PATH="$(${ROOT4DUCKDB_ROOT_CONFIG:-root-config} --libdir):${LD_LIBRARY_PATH:-}"
ROOTCFG="${ROOT4DUCKDB_ROOT_CONFIG:-$(command -v root-config)}"
WORK="$(mktemp -d /tmp/r4d-dict-diagnostics.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT
read -r -a flags <<< "$("$ROOTCFG" --cflags)"
read -r -a libs <<< "$("$ROOTCFG" --libs)"
"$CXX" -std=c++17 -pthread -I"$PROJECT_DIR/include" "${flags[@]}" \
    "$PROJECT_DIR/src/core/root_missing_dictionary_scope.cpp" \
    "$PROJECT_DIR/test/fixtures/test_missing_dictionary_diagnostics.cpp" "${libs[@]}" -o "$WORK/test"
ROOT4DUCKDB_ROOT_DIAGNOSTICS=summary "$WORK/test" 2> "$WORK/summary"
ROOT4DUCKDB_ROOT_DIAGNOSTICS=raw "$WORK/test" 2> "$WORK/raw"
grep -Fxq '[ROOT4DUCKDB][DICT] Missing dictionaries: 2 classes' "$WORK/summary"
grep -Fxq '[ROOT4DUCKDB][DICT] Missing dictionaries: 1 classes' "$WORK/summary"
test "$(grep -Fxc '  Zed' "$WORK/summary")" = 1
grep -Fxq '  Alpha::Type' "$WORK/summary"
grep -Fxq '  Worker' "$WORK/summary"
for log in summary raw; do
    grep -Fq 'regression error must remain visible' "$WORK/$log"
    grep -Fq 'no dictionary for class Unrelated is available' "$WORK/$log"
    grep -Fq 'no dictionary for class Outside is available' "$WORK/$log"
done
test "$(grep -Fc 'no dictionary for class Zed is available' "$WORK/raw")" = 2
if grep -Fq 'no dictionary for class Zed is available' "$WORK/summary"; then
    exit 1
fi
echo '[OK] ROOT dictionary diagnostics'
