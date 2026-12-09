#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_ENV="$PROJECT_DIR/.deps/build-env.sh"

if [[ -z "${ROOT4DUCKDB_ROOT_CONFIG:-}" ]]; then
    "$PROJECT_DIR/scripts/detect-build-environment.sh" --write "$BUILD_ENV"
    # shellcheck disable=SC1090
    source "$BUILD_ENV"
    hash -r
fi

ROOT_CONFIG="${ROOT4DUCKDB_ROOT_CONFIG:-$(command -v root-config || true)}"
TEST_TMP="$(mktemp -d)"
trap 'rm -rf -- "$TEST_TMP"' EXIT

if grep -REn -- '->GetEntry\(|->GetBasket\(' "$PROJECT_DIR/src/serialized"; then
    exit 1
fi

"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror \
    -I"$PROJECT_DIR/include" \
    "$PROJECT_DIR/src/reader/root_primitive_value.cpp" \
    "$PROJECT_DIR/src/reader/root_numeric_buffer.cpp" \
    "$PROJECT_DIR/src/serialized/root_primitive_decoder.cpp" \
    "$PROJECT_DIR/src/serialized/root_serialized_codec_utils.cpp" \
    "$PROJECT_DIR/src/serialized/root_selection_span_set.cpp" \
    "$PROJECT_DIR/src/serialized/root_serialized_codec.cpp" \
    "$PROJECT_DIR/src/serialized/root_serialized_nested_codec.cpp" \
    "$PROJECT_DIR/src/index/root_index_basket_accumulator.cpp" \
    "$PROJECT_DIR/src/index/root_bloom_builder.cpp" \
    "$PROJECT_DIR/src/index/root_bloom_codec.cpp" \
    "$PROJECT_DIR/test/serialized_codec_test.cpp" \
    -o "$TEST_TMP/serialized_codec_test"

"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror -I"$PROJECT_DIR/include" \
    "$PROJECT_DIR/src/serialized/root_selection_span_set.cpp" \
    "$PROJECT_DIR/test/selection_span_set_test.cpp" -o "$TEST_TMP/selection_span_set_test"

"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror -I"$PROJECT_DIR/include" \
    "$PROJECT_DIR/src/reader/root_path.cpp" "$PROJECT_DIR/test/root_path_test.cpp" -o "$TEST_TMP/root_path_test"
"$TEST_TMP/root_path_test"
"$TEST_TMP/selection_span_set_test"

"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror \
    -I"$PROJECT_DIR/include" \
    "$PROJECT_DIR/src/reader/root_block_decoder.cpp" \
    "$PROJECT_DIR/test/root_block_decoder_test.cpp" \
    -pthread -ldl -lz -o "$TEST_TMP/root_block_decoder_test"
"$TEST_TMP/root_block_decoder_test"

"$TEST_TMP/serialized_codec_test"

if [[ -n "$ROOT_CONFIG" && -x "$ROOT_CONFIG" ]]; then
    "${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror \
        $("$ROOT_CONFIG" --cflags) -I"$PROJECT_DIR/include" \
        "$PROJECT_DIR/src/reader/root_block_decoder.cpp" \
        "$PROJECT_DIR/src/reader/root_compressed_section_io.cpp" \
        "$PROJECT_DIR/src/reader/root_compressed_section_map.cpp" \
        "$PROJECT_DIR/src/reader/root_compressed_sections.cpp" \
        "$PROJECT_DIR/src/reader/root_physical_basket.cpp" \
        "$PROJECT_DIR/test/root_physical_basket_test.cpp" \
        $("$ROOT_CONFIG" --libs) -ldl -o "$TEST_TMP/root_physical_basket_test"
    "$TEST_TMP/root_physical_basket_test" "$TEST_TMP/physical.root"
fi

# Opt-in runtime CERT/UB checks; leave ordinary project builds unchanged.
if [[ "${ROOT4DUCKDB_CODEC_UBSAN:-0}" == "1" ]]; then
    "${CXX:-c++}" -std=c++17 -O1 -g -Wall -Wextra -Werror \
        -fsanitize=undefined,float-cast-overflow -fno-sanitize-recover=all \
        -I"$PROJECT_DIR/include" \
        "$PROJECT_DIR/src/reader/root_primitive_value.cpp" \
        "$PROJECT_DIR/src/reader/root_numeric_buffer.cpp" \
        "$PROJECT_DIR/src/serialized/root_primitive_decoder.cpp" \
        "$PROJECT_DIR/src/serialized/root_serialized_codec_utils.cpp" \
        "$PROJECT_DIR/src/serialized/root_selection_span_set.cpp" \
        "$PROJECT_DIR/src/serialized/root_serialized_codec.cpp" \
        "$PROJECT_DIR/src/serialized/root_serialized_nested_codec.cpp" \
        "$PROJECT_DIR/src/index/root_index_basket_accumulator.cpp" \
        "$PROJECT_DIR/src/index/root_bloom_builder.cpp" \
        "$PROJECT_DIR/src/index/root_bloom_codec.cpp" \
        "$PROJECT_DIR/test/serialized_codec_test.cpp" \
        -o "$TEST_TMP/serialized_codec_sanitized"
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$TEST_TMP/serialized_codec_sanitized"
fi
