#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ICEBERG_ENV="$PROJECT_DIR/.deps/iceberg-env.sh"
CACHE="$PROJECT_DIR/build/release/CMakeCache.txt"
DUCKDB="$PROJECT_DIR/build/release/duckdb"

[[ -f "$ICEBERG_ENV" ]] || {
    echo "[ERROR] Missing $ICEBERG_ENV; run ./build-iceberg.sh first" >&2
    exit 1
}
[[ -f "$CACHE" && -x "$DUCKDB" ]] || {
    echo "[ERROR] ROOT4DuckDB is not built; run ./build-root4duckdb.sh" >&2
    exit 1
}

# shellcheck disable=SC1090
source "$ICEBERG_ENV"

if [[ -n "${TMPDIR:-}" ]]; then
    mkdir -p -- "$TMPDIR"
    [[ -w "$TMPDIR" ]] || { echo "[ERROR] TMPDIR is not writable: $TMPDIR" >&2; exit 1; }
fi

CXX="$(sed -n 's/^CMAKE_CXX_COMPILER:[^=]*=//p' "$CACHE" | head -1)"
[[ -x "$CXX" ]] || { echo "[ERROR] Invalid cached compiler: $CXX" >&2; exit 1; }

LIBSTDCPP="$($CXX -print-file-name=libstdc++.so.6)"
LIBGCC="$($CXX -print-file-name=libgcc_s.so.1)"
FAST_ZLIB="$PROJECT_DIR/.deps/zlib-ng/lib"
[[ -f "$FAST_ZLIB/libz.so.1" ]] || { echo '[ERROR] Missing zlib-ng: run bash scripts/build-root-zlib-ng.sh' >&2; exit 1; }
RUNTIME_PATH="$FAST_ZLIB:$(dirname "$LIBSTDCPP"):$(dirname "$LIBGCC")"
if command -v root-config >/dev/null 2>&1; then
    RUNTIME_PATH="$FAST_ZLIB:$(root-config --libdir):$(dirname "$LIBSTDCPP"):$(dirname "$LIBGCC")"
fi
export LD_LIBRARY_PATH="$RUNTIME_PATH:$ROOT4DUCKDB_ICEBERG_PREFIX/lib:$ROOT4DUCKDB_ICEBERG_PREFIX/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

if command -v root-config >/dev/null 2>&1; then
    ROOT_RIO="$(root-config --libdir)/libRIO.so"
    if [[ -f "$ROOT_RIO" ]]; then
        ROOT_LIBS="$(ldd "$ROOT_RIO" 2>&1)" || { echo '[ERROR] Cannot resolve ROOT I/O libraries' >&2; exit 1; }
        if [[ "$ROOT_LIBS" != *"$FAST_ZLIB/libz.so.1"* || "$ROOT_LIBS" == *"not found"* ]]; then
            echo '[ERROR] ROOT does not resolve the project zlib-ng library cleanly' >&2
            exit 1
        fi
    fi
fi

exec "$DUCKDB" "$@"
