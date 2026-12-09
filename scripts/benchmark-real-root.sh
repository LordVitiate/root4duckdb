#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BENCHMARK_BIN="${ROOT4DUCKDB_BENCHMARK_BIN:-$PROJECT_DIR/build/release/extension/root/root_reader_benchmark}"

if [[ $# -lt 4 || $# -gt 6 ]]; then
    echo "Usage: $0 FILE_LIST DICTIONARY PATH_PREFIX COLUMN [THREADS] [REPETITIONS]" >&2
    exit 2
fi

FILE_LIST="$1"
DICTIONARY="$2"
PATH_PREFIX="$3"
COLUMN="$4"
THREADS="${5:-1,4,14}"
REPETITIONS="${6:-3}"
LABEL="${ROOT4DUCKDB_BENCH_LABEL:-Real_ROOT}"

[[ -x "$BENCHMARK_BIN" ]] || { echo "[ERROR] benchmark binary not found: $BENCHMARK_BIN" >&2; exit 1; }
[[ -f "$FILE_LIST" ]] || { echo "[ERROR] ROOT file list not found: $FILE_LIST" >&2; exit 1; }
[[ -f "$DICTIONARY" ]] || { echo "[ERROR] dictionary not found: $DICTIONARY" >&2; exit 1; }

/usr/bin/time -v "$BENCHMARK_BIN"     "--root4duckdb-files=$FILE_LIST"     "--root4duckdb-dictionary=$DICTIONARY"     "--root4duckdb-path=$PATH_PREFIX"     "--root4duckdb-column=$COLUMN"     "--root4duckdb-label=$LABEL"     "--root4duckdb-threads=$THREADS"     "--benchmark_repetitions=$REPETITIONS"     --benchmark_report_aggregates_only=true
