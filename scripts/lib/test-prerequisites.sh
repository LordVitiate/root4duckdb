#!/usr/bin/env bash

check_test_prerequisites() {
    local python
    python="$(command -v "${ROOT4DUCKDB_TEST_PYTHON:-python3}")" || {
        echo '[ERROR] Test Python interpreter not found' >&2
        exit 2
    }
    ICEBERG_TEST_PYTHON=(env "PYTHONPATH=${ROOT4DUCKDB_TEST_PYTHONPATH:-${PYTHONPATH:-}}" "$python")
    if ! "${ICEBERG_TEST_PYTHON[@]}" -c 'import pyarrow, pyiceberg; assert pyiceberg.__version__ == "0.10.0", pyiceberg.__version__'; then
        echo "[ERROR] Integration requires pyiceberg[pyarrow]==0.10.0 for $python" >&2
        "$python" -V >&2
        printf 'Install with: %q -m pip install --no-cache-dir --target /tmp/root4duckdb-test-python %q\n' "$python" 'pyiceberg[pyarrow]==0.10.0' >&2
        echo 'Set ROOT4DUCKDB_TEST_PYTHON to that interpreter and ROOT4DUCKDB_TEST_PYTHONPATH to the matching target directory.' >&2
        exit 2
    fi
}
