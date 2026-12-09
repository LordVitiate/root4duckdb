#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION=2.3.3
JOBS="${1:-8}"
PREFIX="$PROJECT_DIR/.deps/zlib-ng"
LIB="$PREFIX/lib/libz.so.1"

[[ "$JOBS" =~ ^[1-9][0-9]*$ ]] || { echo '[ERROR] Invalid worker count' >&2; exit 2; }
if [[ -f "$LIB" && -f "$PREFIX/VERSION" && "$(<"$PREFIX/VERSION")" == "$VERSION" ]]; then
    exit 0
fi

for cmd in cmake git ctest python3; do
    command -v "$cmd" >/dev/null 2>&1 || { echo "[ERROR] Missing $cmd" >&2; exit 1; }
done

WORK="$(mktemp -d "/tmp/root4duckdb-zlib-ng-$(id -u)-XXXXXXXX")"
STAGE="$PROJECT_DIR/.deps/.zlib-ng-stage-$$"
trap 'rm -rf "$WORK" "$STAGE"' EXIT
git clone -q --depth 1 --branch "$VERSION" --single-branch https://github.com/zlib-ng/zlib-ng.git "$WORK/src"
cmake -S "$WORK/src" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$STAGE" -DCMAKE_INSTALL_LIBDIR=lib -DZLIB_COMPAT=ON -DBUILD_SHARED_LIBS=ON -DBUILD_TESTING=ON -DWITH_GTEST=OFF -DWITH_RUNTIME_CPU_DETECTION=ON -DWITH_NATIVE_INSTRUCTIONS=OFF -DWITH_BENCHMARKS=OFF -DINSTALL_UTILS=OFF
cmake --build "$WORK/build" -j "$JOBS"
ctest --test-dir "$WORK/build" --output-on-failure
cmake --install "$WORK/build"
python3 - "$STAGE/lib/libz.so.1" <<'PY'
import ctypes, pathlib, sys
p=pathlib.Path(sys.argv[1])
if not p.is_file(): raise SystemExit("zlib-ng installation has no libz.so.1")
z=ctypes.CDLL(str(p))
z.zlibVersion.restype=ctypes.c_char_p
v=z.zlibVersion().decode()
if "zlib-ng" not in v: raise SystemExit("unexpected zlib runtime: "+v)
PY
printf '%s\n' "$VERSION" > "$STAGE/VERSION"
if [[ -e "$PREFIX" ]]; then
    mv "$PREFIX" "$WORK/previous"
fi
mv "$STAGE" "$PREFIX"
echo "[OK] zlib-ng $VERSION installed: $LIB"
