#!/usr/bin/env bash
set -euo pipefail

[[ $# -eq 0 || ( $# -eq 1 && "$1" == "--toolchain-only" ) ]] || { echo "Usage: $0 [--toolchain-only]" >&2; exit 2; }
toolchain_only=0
[[ ${1:-} != --toolchain-only ]] || toolchain_only=1

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
deps_dir="$project_dir/.deps"
root_prefix="$deps_dir/community-root"
mamba_bin="$deps_dir/micromamba/bin/micromamba"
export MAMBA_ROOT_PREFIX="$deps_dir/mamba-root"

[[ "$(uname -s)" == Linux ]] || { echo "Community build requires Linux" >&2; exit 2; }
case "$(uname -m)" in
    x86_64) conda_arch=linux-64; compiler_triplet=x86_64-conda-linux-gnu ;;
    aarch64) conda_arch=linux-aarch64; compiler_triplet=aarch64-conda-linux-gnu ;;
    *) echo "[ERROR] Unsupported Linux architecture: $(uname -m)" >&2; exit 2 ;;
esac
# The DuckDB manylinux CI image ships a working HTTPS curl. Keep it
# isolated from conda's libcurl: vcpkg invokes curl after LD_LIBRARY_PATH
# has been extended with the conda environment, which otherwise breaks
# HTTPS downloads with curl exit code 4.
system_curl=/usr/bin/curl
community_tools="$deps_dir/community-tools"
if [[ ! -x "$system_curl" ]]; then
    echo "[ERROR] Community build needs $system_curl for vcpkg downloads" >&2
    exit 1
fi
mkdir -p "$deps_dir/micromamba" "$community_tools"
cat > "$community_tools/curl" <<'EOF'
#!/bin/sh
exec /usr/bin/env -u LD_LIBRARY_PATH /usr/bin/curl "$@"
EOF
chmod 755 "$community_tools/curl"
if ! /usr/bin/env -u LD_LIBRARY_PATH "$system_curl" --version |
        grep -Eq '^Protocols:.*(^|[[:space:]])https([[:space:]]|$)'; then
    echo "[ERROR] System curl cannot handle HTTPS downloads" >&2
    exit 1
fi

if [[ ! -x "$mamba_bin" ]]; then
    curl -fsSL "https://micro.mamba.pm/api/micromamba/$conda_arch/latest" | tar -xj -C "$deps_dir/micromamba" bin/micromamba
fi

if [[ ! -x "$root_prefix/bin/root-config" || ! -x "$root_prefix/bin/$compiler_triplet-g++" ]]; then
    "$mamba_bin" create -y -p "$root_prefix" -c conda-forge --strict-channel-priority \
        'root=6.40.04' "gcc_$conda_arch=14" "gxx_$conda_arch=14" 'cmake>=3.28' ninja nlohmann_json sqlite pkg-config
fi

export ROOT4DUCKDB_DISABLE_PINNED_LCG=1
export ROOT4DUCKDB_ROOT_CONFIG="$root_prefix/bin/root-config"
export CC="$root_prefix/bin/$compiler_triplet-gcc"
export CXX="$root_prefix/bin/$compiler_triplet-g++"
export PATH="$community_tools:$root_prefix/bin:$PATH"
if [[ "$(command -v curl)" != "$community_tools/curl" ]]; then
    echo "[ERROR] vcpkg would not use the isolated HTTPS curl" >&2
    exit 1
fi
export CMAKE_PREFIX_PATH="$root_prefix${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
export LD_LIBRARY_PATH="$root_prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

if ! printf '#include <string.h>\nint main(void) { char key[1] = {0}; explicit_bzero(key, sizeof(key)); return 0; }\n' |
        "$CC" --sysroot=/ -std=gnu11 -Werror=implicit-function-declaration -x c - -o /dev/null; then
    echo "[ERROR] DuckDB 2.0 requires host glibc providing explicit_bzero" >&2
    exit 1
fi

# Fail on bootstrap/sysroot C API incompatibilities before the expensive Iceberg build.
if [[ -f "$project_dir/duckdb/src/include/duckdb.h" ]]; then
    echo "[PRECHECK] Compile ROOT bootstrap against the Community toolchain"
    precheck_duckdb_version="${DUCKDB_VERSION:?DUCKDB_VERSION is required for the Community precheck}"
    precheck_duckdb_version="${precheck_duckdb_version#v}"
    "$CC" -std=gnu11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion \
        -fsyntax-only -DROOT4DUCKDB_BUILD_DUCKDB_VERSION="\"$precheck_duckdb_version\"" \
        -DROOT4DUCKDB_BUILD_VERSION="\"$(cat "$project_dir/VERSION")\"" \
        -I"$project_dir/duckdb/src/include" \
        -I"$project_dir/include" \
        "$project_dir/src/core/root_bootstrap.c"
fi

((toolchain_only == 0)) || exit 0
"$project_dir/build-iceberg.sh" --jobs "${ROOT4DUCKDB_COMMUNITY_JOBS:-2}"
