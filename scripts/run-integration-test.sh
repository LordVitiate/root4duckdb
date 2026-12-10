#!/usr/bin/env bash
set -Eeuo pipefail

trap 'status=$?; printf "[ERROR] integration failed: line=%d status=%d command=%s\n" \
    "$LINENO" "$status" "$BASH_COMMAND" >&2' ERR

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_ENV="$PROJECT_DIR/.deps/build-env.sh"
if [[ ! -f "$BUILD_ENV" ]]; then
    echo "missing ROOT4DuckDB build environment: $BUILD_ENV" >&2
    exit 2
fi
# shellcheck disable=SC1090
source "$BUILD_ENV"
hash -r

source "$PROJECT_DIR/scripts/lib/test-prerequisites.sh"
check_test_prerequisites

FIXTURE_DIR="$PROJECT_DIR/test/fixtures"
WORK_DIR="${ROOT4DUCKDB_TEST_DIR:-$(mktemp -d /tmp/root4duckdb-it.XXXXXX)}"
# Use the environment-aware launcher so Iceberg and compiler runtimes
# match the successful build. Explicit DUCKDB_BIN overrides remain supported.
DUCKDB_BIN="${DUCKDB_BIN:-$PROJECT_DIR/run-duckdb.sh}"
CMAKE_CACHE="$PROJECT_DIR/build/release/CMakeCache.txt"
CACHED_ROOT_CONFIG=""
if [[ -r "$CMAKE_CACHE" ]]; then
    CACHED_ROOT_CONFIG="$(sed -n 's/^ROOT4DUCKDB_ROOT_CONFIG_EXECUTABLE:[^=]*=//p' "$CMAKE_CACHE" | head -n 1)"
fi
ROOT_CONFIG_BIN="${ROOT4DUCKDB_ROOT_CONFIG:-${CACHED_ROOT_CONFIG:-}}"
if [[ -z "$ROOT_CONFIG_BIN" ]]; then
    ROOT_CONFIG_BIN="$(command -v root-config || true)"
fi
if [[ -n "$CACHED_ROOT_CONFIG" && -n "${ROOT4DUCKDB_ROOT_CONFIG:-}" ]]; then
    compiled_root="$("$CACHED_ROOT_CONFIG" --libdir)"
    requested_root="$("$ROOT4DUCKDB_ROOT_CONFIG" --libdir)"
    if [[ "$(readlink -f "$compiled_root/libCore.so")" != "$(readlink -f "$requested_root/libCore.so")" ]]; then
        echo "integration test ROOT differs from the ROOT used by CMake" >&2
        echo "CMake ROOT: $CACHED_ROOT_CONFIG" >&2
        echo "Environment ROOT: $ROOT4DUCKDB_ROOT_CONFIG" >&2
        exit 2
    fi
fi
if [[ -z "$ROOT_CONFIG_BIN" || ! -x "$ROOT_CONFIG_BIN" ]]; then
    echo "missing required ROOT configuration executable: $ROOT_CONFIG_BIN" >&2
    exit 2
fi

ROOT_LIBDIR="$(readlink -f "$("$ROOT_CONFIG_BIN" --libdir)")"
ROOT_BINDIR="$("$ROOT_CONFIG_BIN" --bindir)"
ROOT_INCDIR="$("$ROOT_CONFIG_BIN" --incdir)"
if [[ ! -x "$ROOT_BINDIR/rootcling" || ! -f "$ROOT_LIBDIR/libCore.so" ]]; then
    echo "ROOT tools or libraries are missing from $ROOT_BINDIR / $ROOT_LIBDIR" >&2
    exit 2
fi

root_library_directory_compatible() {
    local candidate="$1" library
    for library in libCore.so libRIO.so libTree.so libHist.so libCling.so libMathCore.so; do
        if [[ -e "$candidate/$library" &&
              "$(readlink -f "$candidate/$library")" != "$(readlink -f "$ROOT_LIBDIR/$library")" ]]; then
            return 1
        fi
    done
    return 0
}

ROOT_RUNTIME_PATH="$ROOT_LIBDIR"
IFS=: read -r -a existing_runtime_paths <<< "${LD_LIBRARY_PATH:-}"
for runtime_path in "${existing_runtime_paths[@]}"; do
    [[ -n "$runtime_path" && "$runtime_path" != "$ROOT_LIBDIR" ]] || continue
    if root_library_directory_compatible "$runtime_path"; then
        ROOT_RUNTIME_PATH+=":$runtime_path"
    else
        echo "[ROOT] ignoring conflicting library directory: $runtime_path" >&2
    fi
done
export ROOTSYS="$("$ROOT_CONFIG_BIN" --prefix)"
export ROOT4DUCKDB_ROOT_CONFIG="$ROOT_CONFIG_BIN"
export PATH="$ROOT_BINDIR:$PATH"
export LD_LIBRARY_PATH="$ROOT_RUNTIME_PATH"
export ROOT_LIBRARY_PATH="$WORK_DIR/build:$ROOT_LIBDIR"
export ROOT_INCLUDE_PATH="$ROOT_INCDIR:$FIXTURE_DIR"
ROOT_DEPENDENCY_STATUS=0
ROOT_DEPENDENCY_REPORT="$(ldd -v "$ROOT_LIBDIR/libCore.so" 2>&1)" || ROOT_DEPENDENCY_STATUS=$?
if ((ROOT_DEPENDENCY_STATUS != 0)) || grep -Eq 'not found|no version information available' <<< "$ROOT_DEPENDENCY_REPORT"; then
    echo "[ROOT] incompatible shared-library dependencies for $ROOT_LIBDIR/libCore.so" >&2
    grep -E 'not found|no version information available' <<< "$ROOT_DEPENDENCY_REPORT" >&2 || true
    echo "[ROOT] use a matching LCG view (LCG_110a for ROOT 6.40.04), not LCG_110" >&2
    exit 2
fi
echo "[ROOT] version=$("$ROOT_CONFIG_BIN" --version) config=$ROOT_CONFIG_BIN" >&2
echo "[ROOT] bin=$ROOT_BINDIR lib=$ROOT_LIBDIR" >&2

validate_fixture_runtime() {
    local executable="$1" library actual expected dependencies
    if ! dependencies="$(ldd "$executable" 2>&1)"; then
        printf '[ERROR] Cannot inspect ROOT runtime dependencies: %s\n%s\n' "$executable" "$dependencies" >&2
        return 2
    fi
    for library in libCore.so libRIO.so libTree.so; do
        actual="$(awk -v library="$library" '$1 == library && $2 == "=>" {print $3; exit}' <<< "$dependencies")"
        expected="$(readlink -f "$ROOT_LIBDIR/$library")"
        if [[ -z "$actual" || ! -e "$actual" || "$(readlink -f "$actual")" != "$expected" ]]; then
            echo "ROOT runtime mismatch for $executable: $library" >&2
            echo "Expected: $expected" >&2
            echo "Resolved: ${actual:-missing}" >&2
            return 2
        fi
    done
}
if [[ ! -x "$DUCKDB_BIN" ]]; then
    echo "DuckDB shell not found: $DUCKDB_BIN" >&2
    exit 2
fi

profile_metric() {
    local label="$1"
    python3 -c '
import re
import sys

label = sys.argv[1]
text = sys.stdin.read()
position = text.find(label)
if position < 0:
    raise SystemExit(2)
match = re.search(r"\d+", text[position + len(label):position + len(label) + 512])
if match is None:
    raise SystemExit(2)
print(match.group(0))
' "$label"
}

if [[ -e "$WORK_DIR" && ! -d "$WORK_DIR" ]] ||
   [[ -d "$WORK_DIR" && -n "$(find "$WORK_DIR" -mindepth 1 -maxdepth 1 -print -quit)" ]]; then
    echo "integration test directory must be empty: $WORK_DIR" >&2
    exit 2
fi
mkdir -p "$WORK_DIR/data" "$WORK_DIR/build" "$WORK_DIR/legacy" "$WORK_DIR/legacy-build"

ROOT_REGISTERED_STATUS=0
ROOT_REGISTERED="$("$DUCKDB_BIN" -csv -noheader :memory: \
    -c "SELECT count(*) > 0 FROM duckdb_functions() WHERE function_name = 'read_root';" 2>&1)" ||
    ROOT_REGISTERED_STATUS=$?
if ((ROOT_REGISTERED_STATUS != 0)); then
    echo "[ERROR] DuckDB CLI registration probe failed (exit=$ROOT_REGISTERED_STATUS): $DUCKDB_BIN" >&2
    echo "$ROOT_REGISTERED" >&2
    exit "$ROOT_REGISTERED_STATUS"
fi
DUCKDB_ARGS=(-bail)
if [[ "$ROOT_REGISTERED" == "false" ]]; then
    ROOT_EXTENSION="$PROJECT_DIR/build/release/extension/root/root.duckdb_extension"
    if [[ ! -f "$ROOT_EXTENSION" ]]; then
        echo "ROOT extension is not built: $ROOT_EXTENSION" >&2
        exit 2
    fi
    DUCKDB_ARGS=(-unsigned -bail -cmd "LOAD '$ROOT_EXTENSION';")
elif [[ "$ROOT_REGISTERED" != "true" ]]; then
    echo "unable to determine ROOT registration in $DUCKDB_BIN: $ROOT_REGISTERED" >&2
    exit 2
fi
LOADED_REGISTERED_STATUS=0
LOADED_REGISTERED="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    -c "SELECT count(*) > 0 FROM duckdb_functions() WHERE function_name = 'read_root';" 2>&1)" ||
    LOADED_REGISTERED_STATUS=$?
if ((LOADED_REGISTERED_STATUS != 0)); then
    echo "[ERROR] DuckDB extension LOAD/registration probe failed (exit=$LOADED_REGISTERED_STATUS)" >&2
    echo "$LOADED_REGISTERED" >&2
    exit "$LOADED_REGISTERED_STATUS"
fi
if [[ "$LOADED_REGISTERED" != "true" ]]; then
    echo "read_root was not registered in DuckDB CLI: $LOADED_REGISTERED" >&2
    exit 2
fi

bash "$PROJECT_DIR/scripts/test-root-dictionary-diagnostics.sh"

VARIABLE_FIXTURE="$WORK_DIR/variable-physical.root"
"$ROOT_BINDIR/root" -l -b -q "$FIXTURE_DIR/make_physical.C(\"$VARIABLE_FIXTURE\")"
VARIABLE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*)=1 AND bool_and(is_container AND is_primitive AND NOT is_fixed_array)
FROM root_describe('$VARIABLE_FIXTURE','/Events') WHERE name='Muon_pt';
SELECT count(*)=6 AND list(entry_id ORDER BY entry_id,Muon_pt_idx)=[1,1,2,4,4,4]
    AND list(Muon_pt_idx ORDER BY entry_id,Muon_pt_idx)=[0,1,0,0,1,2]
    AND list(value ORDER BY entry_id,Muon_pt_idx)=[10,11,20,40,41,42]
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_pt',reader_mode:='serialized');
SELECT count(*)=3 AND sum(value)=70
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_pt') WHERE Muon_pt_idx=0;
SELECT count(*)=6 AND list(entry_id ORDER BY entry_id,Muon_charge_idx)=[1,1,2,4,4,4]
    AND list(Muon_charge_idx ORDER BY entry_id,Muon_charge_idx)=[0,1,0,0,1,2]
    AND list(value ORDER BY entry_id,Muon_charge_idx)=[1,-1,1,1,-1,1]
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_charge');
CREATE TEMP TABLE counted_join AS
SELECT p.entry_id,p.Muon_pt_idx AS idx,p.value AS pt,c.value AS charge
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_pt') p
JOIN read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_charge') c
ON p.entry_id=c.entry_id AND p.Muon_pt_idx=c.Muon_charge_idx
ORDER BY 1,2;
SELECT count(*)=6 AND list(entry_id ORDER BY entry_id,idx)=[1,1,2,4,4,4]
    AND list(idx ORDER BY entry_id,idx)=[0,1,0,0,1,2]
    AND list(pt ORDER BY entry_id,idx)=[10,11,20,40,41,42]
    AND list(charge ORDER BY entry_id,idx)=[1,-1,1,1,-1,1]
    AND sum(pt)=164 AND sum(charge)=2
FROM counted_join;
SQL
)"
if [[ "$VARIABLE_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "counted ROOT leaf regression: $VARIABLE_RESULT" >&2
    exit 1
fi
echo '[OK] counted ROOT leaves preserve indices and empty collections'

# Keep the original optimized aggregate check: correct projected rows alone
# do not establish that an optimized aggregate over the same join is correct.
COUNTED_JOIN_AGGREGATE_SQL="SELECT count(*)=6 AND sum(p.value)=164 AND sum(c.value)=2
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_pt') p
JOIN read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_charge') c
ON p.entry_id=c.entry_id AND p.Muon_pt_idx=c.Muon_charge_idx;"
COUNTED_JOIN_AGGREGATE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
$COUNTED_JOIN_AGGREGATE_SQL
PRAGMA disable_optimizer;
$COUNTED_JOIN_AGGREGATE_SQL
SQL
)"
if [[ "$COUNTED_JOIN_AGGREGATE_RESULT" != $'true\ntrue' ]]; then
    echo "counted ROOT join aggregate regression (optimized, unoptimized): $COUNTED_JOIN_AGGREGATE_RESULT" >&2
    "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: <<SQL
SELECT count(*),sum(p.value),sum(c.value)
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_pt') p
JOIN read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_charge') c
ON p.entry_id=c.entry_id AND p.Muon_pt_idx=c.Muon_charge_idx;
EXPLAIN $COUNTED_JOIN_AGGREGATE_SQL
SQL
    exit 1
fi
echo '[OK] counted ROOT join aggregates agree with and without optimization'

STL_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*)=1 AND bool_and(is_container AND is_primitive AND root_type='vector<float>')
FROM root_describe('$VARIABLE_FIXTURE','/Vectors') WHERE path='/Vectors/Particles/pt';
SELECT count(*)=6 AND list(entry_id ORDER BY entry_id,pt_idx)=[1,1,2,4,4,4]
    AND list(pt_idx ORDER BY entry_id,pt_idx)=[0,1,0,0,1,2]
    AND list(value ORDER BY entry_id,pt_idx)=[10,11,20,40,41,42]
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Vectors/Particles/pt',reader_mode:='serialized');
SELECT count(*)=3 AND sum(value)=70
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Vectors/Particles/pt') WHERE pt_idx=0;
SELECT count(*)=6 AND min(value)=9007199254741003::UBIGINT AND max(value)=9007199254741035::UBIGINT
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Vectors/Particles/key');
SQL
)"
if [[ "$STL_RESULT" != $'true\ntrue\ntrue\ntrue' ]]; then
    echo "standalone primitive vector regression: $STL_RESULT" >&2
    exit 1
fi
echo '[OK] standalone ROOT vectors preserve exact values and coordinates'

COLLECTION_SCHEMA="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*)=1 AND bool_and(name='value' AND kind='PRIMITIVE' AND root_type='float')
FROM root_describe('$VARIABLE_FIXTURE','/Vectors/Particles/pt');
SELECT count(*)=1 AND bool_and(name='value' AND kind='PRIMITIVE')
FROM root_describe('$VARIABLE_FIXTURE','/Events/Muon_pt');
SELECT count(*)=5 AND sum(nMuon)=6
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events');
SQL
)"
if [[ "$COLLECTION_SCHEMA" != $'true\ntrue\ntrue' ]]; then
    echo "primitive collection schema regression: $COLLECTION_SCHEMA" >&2
    exit 1
fi
for path in /Events/nMuon /Events/Muon_pt/value /Vectors/Particles/pt/value; do
    if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: \
        -c "SELECT * FROM read_root('$VARIABLE_FIXTURE',path_prefix:='$path');" \
        > "$WORK_DIR/physical-scalar-selector.log" 2>&1; then
        echo "scalar path was accepted: $path" >&2
        exit 1
    fi
    grep -Fq 'must select an object or collection' "$WORK_DIR/physical-scalar-selector.log"
done
echo '[OK] physical relation selectors reject scalar leaves'

VECTOR_INDEX_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*)=1 FROM root_build_index('$VARIABLE_FIXTURE','Vectors','/Vectors/Particles/pt/value',
    '$WORK_DIR/vector_index',reader_mode:='serialized',catalog_mode:='sqlite',index_threads:=1)
WHERE status='OK';
SELECT count(*)=6 AND list(value ORDER BY entry_id,pt_idx)=[10,11,20,40,41,42]
    AND list(pt_idx ORDER BY entry_id,pt_idx)=[0,1,0,0,1,2]
FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized');
SQL
)"
if [[ "$VECTOR_INDEX_RESULT" != $'true\ntrue' ]]; then
    echo "standalone primitive vector indexed path regression: $VECTOR_INDEX_RESULT" >&2
    exit 1
fi
echo '[OK] standalone ROOT vector indexed value path'

"$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: < "$PROJECT_DIR/test/graph/selection.sql" > "$WORK_DIR/graph-selection.log"
if ! grep -Fq 'Graph Selection:' "$WORK_DIR/graph-selection.log" ||
   ! grep -Fq 'Graph Runtime Keys' "$WORK_DIR/graph-selection.log"; then
    echo "graph selection optimizer did not publish runtime keys in the native plan" >&2
    exit 1
fi
GRAPH_NATIVE_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail :memory: <<'SQL'
SET threads=1;
SET disabled_optimizers='compressed_materialization';
CREATE TEMP TABLE graph_blocks AS SELECT i AS id,i//245760 AS a,(i//122880)%2 AS b FROM range(491520) r(i);
CREATE TEMP TABLE graph_keys AS SELECT * FROM (VALUES (0::BIGINT,0::BIGINT),(1::BIGINT,1::BIGINT)) t(a,b);
SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT sum(t.id) AS total FROM graph_blocks t SEMI JOIN graph_keys k USING(a,b);
SET root_graph_selection=true;
SELECT CASE WHEN (SELECT sum(t.id) FROM graph_blocks t SEMI JOIN graph_keys k USING(a,b))=(SELECT total FROM graph_expected) THEN true ELSE error('graph pruning changed result') END;
EXPLAIN ANALYZE SELECT sum(t.id) FROM graph_blocks t SEMI JOIN graph_keys k USING(a,b);
SQL
)"
if ! grep -Eq 'Row Groups Scanned: *2 */ *4' <<< "$GRAPH_NATIVE_PROFILE" ||
   ! grep -Fq 'Graph Runtime Keys' <<< "$GRAPH_NATIVE_PROFILE" ||
   ! grep -Fq 'bounded envelopes' "$WORK_DIR/graph-selection.log"; then
    echo "graph native row-group or large selection regression: $GRAPH_NATIVE_PROFILE" >&2
    exit 1
fi
for graph_case in DEFAULT OFFSET; do
    graph_profile="$(sed -n "/GRAPH_PROFILE_${graph_case}/,/GRAPH_PROFILE_${graph_case}_END/p" "$WORK_DIR/graph-selection.log")"
    if ! grep -Fq 'Graph Runtime Keys' <<< "$graph_profile"; then
        echo "graph selection inactive under default optimizers: $graph_case" >&2
        exit 1
    fi
done
if ! grep -Fq 'budget fallback' "$WORK_DIR/graph-selection.log"; then
    echo "graph selection did not report the memory-budget fallback" >&2
    exit 1
fi
GRAPH_ROOT_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SET threads=1;
SET disabled_optimizers='compressed_materialization';
CREATE TEMP TABLE graph_keys AS SELECT source_id,entry_id,pt_idx FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized') WHERE value IN (11,42);
SET root_graph_selection=true;
SELECT list(t.value ORDER BY t.value)=[11,42] FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized') t SEMI JOIN graph_keys k USING(source_id,entry_id,pt_idx);
SQL
)"
if [[ "$GRAPH_ROOT_RESULT" != true ]]; then
    echo "graph ROOT composite selection regression: $GRAPH_ROOT_RESULT" >&2
    exit 1
fi
GRAPH_ROOT_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: <<SQL
SET threads=1;
SET disabled_optimizers='compressed_materialization';
CREATE TEMP TABLE graph_keys AS SELECT source_id,entry_id,pt_idx FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized') WHERE value IN (11,42);
SET root_graph_selection=true;
EXPLAIN ANALYZE SELECT t.value FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized') t SEMI JOIN graph_keys k USING(source_id,entry_id,pt_idx);
SQL
)"
if ! grep -Fq 'Graph Selection:' <<< "$GRAPH_ROOT_PROFILE" ||
   ! grep -Fq 'Graph Runtime Keys' <<< "$GRAPH_ROOT_PROFILE"; then
    echo "graph ROOT scan did not receive runtime keys: $GRAPH_ROOT_PROFILE" >&2
    exit 1
fi
if ! grep -Fq 'Graph Coordinate Selection' <<< "$GRAPH_ROOT_PROFILE" ||
   [[ "$(profile_metric 'Decoded Values' <<< "$GRAPH_ROOT_PROFILE")" != 2 ]]; then
    echo "graph ROOT coordinate selection did not restrict decoding: $GRAPH_ROOT_PROFILE" >&2
    exit 1
fi
GRAPH_EVENT_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SET threads=1;
SET disabled_optimizers='compressed_materialization';
CREATE TEMP TABLE graph_keys AS SELECT event_fk,pt_idx FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized') WHERE value IN (11,42);
SET root_graph_selection=true;
SELECT list(t.value ORDER BY t.value)=[11,42] FROM read_root_dataset('$WORK_DIR/vector_index','/Vectors/Particles/pt/value',reader_mode:='serialized') t SEMI JOIN graph_keys k USING(event_fk,pt_idx);
SQL
)"
if [[ "$GRAPH_EVENT_RESULT" != true ]]; then
    echo "graph ROOT event coordinate selection regression: $GRAPH_EVENT_RESULT" >&2
    exit 1
fi
echo '[OK] graph selection SQL regression matrix and ROOT composite selection'


VARIABLE_PROGRESS="$(ROOT4DUCKDB_DEBUG=1 ROOT4DUCKDB_SCAN_PROGRESS=log "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: \
    -c "EXPLAIN ANALYZE SELECT sum(value) FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/Events/Muon_pt') WHERE entry_id BETWEEN 1 AND 4;" 2> "$WORK_DIR/variable-progress.log")"
if [[ "$(profile_metric 'ROOT Entries Advanced' <<< "$VARIABLE_PROGRESS")" != 4 ]] ||
   ! grep -Fq '[ROOT4DUCKDB][SCAN_PROGRESS] direct advanced_entries=4/4' "$WORK_DIR/variable-progress.log" ||
   ! grep -Eq '\[tid=[0-9]+\]\[cpp_thread=' "$WORK_DIR/variable-progress.log"; then
    echo "direct progress regression: $VARIABLE_PROGRESS" >&2
    exit 1
fi
cp "$VARIABLE_FIXTURE" "$WORK_DIR/variable-second.root"
MULTI_VARIABLE_PROGRESS="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: \
    -c "EXPLAIN ANALYZE SELECT sum(value) FROM read_root('$WORK_DIR/variable-*.root',path_prefix:='/Events/Muon_pt') WHERE entry_id BETWEEN 1 AND 4;")"
if [[ "$(profile_metric 'ROOT Entries Advanced' <<< "$MULTI_VARIABLE_PROGRESS")" != 8 ]] ||
   [[ "$(profile_metric 'ROOT Completed Files' <<< "$MULTI_VARIABLE_PROGRESS")" != 2 ]]; then
    echo "multi-file direct progress regression: $MULTI_VARIABLE_PROGRESS" >&2
    exit 1
fi
echo '[OK] direct progress accounts for entry ranges and file transitions'

(
    cd "$PROJECT_DIR"
    iceberg_fixture="$WORK_DIR/iceberg-physical.root"
    iceberg_catalog="$WORK_DIR/index_interop"
    "$ROOT_BINDIR/root" -l -b -q "$FIXTURE_DIR/make_physical.C(\"$iceberg_fixture\")"
    for generation in 1 2; do
        result="$(ROOT4DUCKDB_INDEX_PROGRESS=log "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: 2> "$WORK_DIR/index-progress-$generation.log" <<SQL
SELECT count(*) FROM root_build_index(
    '$iceberg_fixture','spdsim','/spdsim/MCTracks/fUniqueID,/spdsim/event_x','$iceberg_catalog',
    reader_mode:='serialized',catalog_mode:='sqlite',index_threads:=1,update_mode:='replace')
WHERE status='OK';
SQL
)"
        if [[ "$result" != 1 ]]; then
            cat "$WORK_DIR/index-progress-$generation.log" >&2
            echo "[ERROR] Iceberg interoperability fixture generation $generation failed: $result" >&2
            exit 1
        fi
        grep -Fq '[ROOT4DUCKDB][INDEX] phase=inspecting completed=0/1' "$WORK_DIR/index-progress-$generation.log"
        grep -Fq '[ROOT4DUCKDB][INDEX] phase=completed completed=1/1' "$WORK_DIR/index-progress-$generation.log"
        if grep -q $'\033' "$WORK_DIR/index-progress-$generation.log"; then
            echo "ANSI escape in redirected index progress" >&2
            exit 1
        fi
    done
    result="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: <<SQL
SELECT count(*)=3 AND sum(value)=24 FROM read_root_dataset('$iceberg_catalog','/spdsim/event_x',reader_mode:='serialized');
SELECT count(*)=3 AND sum(value)=306 FROM read_root_dataset('$iceberg_catalog','/spdsim/MCTracks/fUniqueID',reader_mode:='serialized');
SQL
)"
    if [[ "$result" != $(printf 'true\ntrue') ]]; then
        echo "[ERROR] Iceberg interoperability fixture ROOT value mismatch: $result" >&2
        exit 1
    fi
    "${ICEBERG_TEST_PYTHON[@]}" -u "$PROJECT_DIR/test/production/test_iceberg_interop.py" "$iceberg_catalog"
    echo "[OK] independent PyIceberg v2 interoperability"
    "${ICEBERG_TEST_PYTHON[@]}" -u "$PROJECT_DIR/test/production/test_iceberg_refresh.py" \
        "$DUCKDB_BIN" "$PROJECT_DIR/build/release/extension/root/root.duckdb_extension" "$iceberg_fixture" "$ROOT_BINDIR/root"
    echo "[OK] Iceberg incremental refresh and snapshot retention"
)

# shellcheck source=lib/fixtures.sh
source "$PROJECT_DIR/scripts/lib/fixtures.sh"
CXX_BIN="${CXX:-c++}"
build_root_fixture "$FIXTURE_DIR" "$WORK_DIR/build" TestEvent make_fixture "$CXX_BIN" "$ROOT_CONFIG_BIN"
validate_fixture_runtime "$WORK_DIR/build/make_fixture"
echo "[ROOT] fixture dictionary=$WORK_DIR/build/libTestEvent_rdict.pcm" >&2
"$WORK_DIR/build/make_fixture" "$WORK_DIR/data"

# Stress fixtures must not contaminate the original '*.root' glob used
# by the mixed-layout regression (a, b, c, packed, ancestor).
mv "$WORK_DIR/data/cursor.root" "$WORK_DIR/cursor.root"
mv "$WORK_DIR/data/serialized_page.root" "$WORK_DIR/serialized_page.root"
for name in browser physical_split compression_sections class_collision class_ambiguous class_collision_paged prefetch string_selection; do
    mv "$WORK_DIR/data/$name.root" "$WORK_DIR/$name.root"
done
if [[ "$(find "$WORK_DIR/data" -maxdepth 1 -type f -name '*.root' | wc -l)" -ne 5 ]]; then
    echo "unexpected general ROOT fixture count after cursor isolation" >&2
    find "$WORK_DIR/data" -maxdepth 1 -type f -name '*.root' -print >&2
    exit 1
fi

STRING_SELECTION_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: <<SQL
CREATE TEMP VIEW auto_detectors AS SELECT * FROM read_root('$WORK_DIR/string_selection.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so', path_prefix := '/TestSetup/detectors', reader_mode := 'auto');
CREATE TEMP VIEW object_detectors AS SELECT * FROM read_root('$WORK_DIR/string_selection.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so', path_prefix := '/TestSetup/detectors', reader_mode := 'object');
WITH a AS (SELECT entry_id,detectors_idx,name,code FROM auto_detectors WHERE name IN ('A','C')),
     b AS (SELECT entry_id,detectors_idx,name,code FROM object_detectors WHERE name IN ('A','C'))
SELECT (SELECT count(*) FROM a)=3 AND NOT EXISTS ((SELECT * FROM a EXCEPT ALL SELECT * FROM b)
    UNION ALL (SELECT * FROM b EXCEPT ALL SELECT * FROM a));
SELECT list(code ORDER BY entry_id,detectors_idx)=[10,30,50] FROM auto_detectors WHERE name IN ('A','C');
SELECT list(name ORDER BY entry_id,detectors_idx)=['A','C','A'] FROM auto_detectors WHERE name IN ('A','C');
SELECT list(name ORDER BY entry_id,detectors_idx)=['C','B','A'] FROM auto_detectors WHERE code>=30;
SELECT count(*)=0 FROM auto_detectors WHERE name='missing';
SQL
)"
if [[ "$STRING_SELECTION_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "semantic string filter auto/object parity failed: $STRING_SELECTION_RESULT" >&2
    exit 1
fi
echo "[OK] semantic string predicates preserve auto/object row parity" >&2

PREFETCH_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SET threads=1;
SELECT list(value ORDER BY entry_id) = [0,1,8,11]
FROM read_root('$WORK_DIR/prefetch.root', path_prefix := '/Prefetch',
    entry_selection := '{"$WORK_DIR/prefetch.root":{"entries":[0,1,8,11]}}');
SELECT list(value ORDER BY entry_id) = [0,8]
FROM read_root('$WORK_DIR/prefetch.root', path_prefix := '/Prefetch',
    entry_selection := '{"$WORK_DIR/prefetch.root":{"entries":[0,1,8,11]}}')
WHERE entry_id IN (0,8);
SQL
)"
if [[ "$PREFETCH_RESULT" != $'true\ntrue' ]]; then
    echo "sparse prefetch changed selected rows: $PREFETCH_RESULT" >&2
    exit 1
fi
if [[ "$(uname -s)" == Linux ]]; then
    PREFETCH_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SET threads=1;
EXPLAIN ANALYZE SELECT sum(value)
FROM read_root('$WORK_DIR/prefetch.root', path_prefix := '/Prefetch',
    entry_selection := '{"$WORK_DIR/prefetch.root":{"entries":[0,1,8,11]}}')
WHERE entry_id IN (0,8);
SQL
)"
    if [[ "$(profile_metric 'ROOT Prefetch Planned Baskets' <<<"$PREFETCH_PROFILE" || true)" != 2 ]]; then
        echo "sparse prefetch did not plan exactly two selected baskets: $PREFETCH_PROFILE" >&2
        exit 1
    fi
fi
echo "[OK] sparse prefetch intersects source and SQL selections without unrelated basket hints" >&2

INDEXED_PREFETCH_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SET threads=1;
SELECT count(*) = 1 FROM root_build_index(
    '$WORK_DIR/prefetch.root', 'IndexedPrefetch', '/TestEvent/run',
    '$WORK_DIR/index_prefetch', dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite', index_threads := 1, bloom_bytes := 0, allow_partial := false)
WHERE status='OK';
SELECT count(*) = 1 AND bool_and(state = 'COMMITTED' AND length(root_snapshot_id) > 0)
FROM root_iceberg_metadata_scan('$WORK_DIR/index_prefetch','commits',0,[]::VARCHAR[],[]::VARCHAR[]);
SELECT count(*) = 1
FROM root_iceberg_metadata_scan('$WORK_DIR/index_prefetch','commits',0,[]::VARCHAR[],[]::VARCHAR[]);
SET VARIABLE prefetch_source = (SELECT min(source_id) FROM read_root_dataset(
    '$WORK_DIR/index_prefetch', '/TestEvent/run', dictionary := '$WORK_DIR/build/libTestEvent.so'));
SET VARIABLE prefetch_entries = json_object(getvariable('prefetch_source'),json_object('entries',[0,2,8,11]))::VARCHAR;
SELECT list(value ORDER BY entry_id) = [0,2,8,11]
FROM read_root_dataset('$WORK_DIR/index_prefetch', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so', entry_selection := getvariable('prefetch_entries'));
SELECT list(value ORDER BY entry_id) = [0,2,8]
FROM read_root_dataset('$WORK_DIR/index_prefetch', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so', entry_selection := getvariable('prefetch_entries'))
WHERE entry_id IN (0,2,8);
SQL
)"
if [[ "$INDEXED_PREFETCH_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "indexed sparse prefetch parity: $INDEXED_PREFETCH_RESULT" >&2
    exit 1
fi
if [[ "$(uname -s)" == Linux ]]; then
    INDEXED_PREFETCH_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SET threads=1;
SET VARIABLE prefetch_source = (SELECT min(source_id) FROM read_root_dataset(
    '$WORK_DIR/index_prefetch', '/TestEvent/run', dictionary := '$WORK_DIR/build/libTestEvent.so'));
SET VARIABLE prefetch_entries = json_object(getvariable('prefetch_source'),json_object('entries',[0,2,8,11]))::VARCHAR;
EXPLAIN ANALYZE SELECT sum(value)
FROM read_root_dataset('$WORK_DIR/index_prefetch', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so', entry_selection := getvariable('prefetch_entries'))
WHERE entry_id IN (0,2,8);
SQL
)"
    if [[ "$(profile_metric 'ROOT Prefetch Planned Baskets' <<<"$INDEXED_PREFETCH_PROFILE" || true)" != 2 ]]; then
        echo "indexed prefetch must deduplicate clipped tasks: $INDEXED_PREFETCH_PROFILE" >&2
        exit 1
    fi
fi
echo "[OK] indexed sparse prefetch uses shared basket windows with exact row parity" >&2

CLASS_COLLISION_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 1 AND min(run) = 800
FROM read_root('$WORK_DIR/class_collision.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
               path_prefix := '/TestEvent', reader_mode := 'serialized');
SELECT count(*) = 3 AND list(u ORDER BY vecHit_idx) = [1.0,2.0,3.0]
FROM read_root('$WORK_DIR/class_collision.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
               path_prefix := '/TestEvent/vecHit', reader_mode := 'object');
SELECT count(*) = 3 AND list(u ORDER BY vecHit_idx) = [1.0,2.0,3.0]
FROM read_root('$WORK_DIR/class_collision.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
               path_prefix := '/TestEvent/vecHit', reader_mode := 'auto');
SELECT count(*) = 4099 AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 4098 AND sum(u) = 8398851
FROM read_root('$WORK_DIR/class_collision_paged.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
               path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized');
SQL
)"
if [[ "$CLASS_COLLISION_RESULT" != $'true\ntrue\ntrue\ntrue' ]]; then
    echo "same-class ROOT tree identity regression: $CLASS_COLLISION_RESULT" >&2
    exit 1
fi
echo "[OK] exact ROOT TTree identity beats earlier same-class branch" >&2

for fixture in class_ambiguous physical_split; do
    if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: -c "SELECT * FROM read_root('$WORK_DIR/$fixture.root',dictionary := '$WORK_DIR/build/libTestEvent.so',path_prefix := '/TestEvent',reader_mode := 'object');" > "$WORK_DIR/ambiguous-$fixture.log" 2>&1; then
        echo "ambiguous ROOT class accepted: $fixture" >&2
        exit 1
    fi
    grep -Eq 'Ambiguous ROOT class (tree|branch)' "$WORK_DIR/ambiguous-$fixture.log"
done

BROWSE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*)=5 AND count(DISTINCT path)=5
FROM root_describe('$WORK_DIR/browser.root','/') WHERE kind='TREE';
SELECT count(*)=3 AND count(DISTINCT path)=3 AND bool_and(kind='CONTAINER')
    AND count(*) FILTER (WHERE root_type='TClonesArray<TNamed>')=2
    AND count(*) FILTER (WHERE root_type='TClonesArray<TObjString>')=1
FROM root_describe('$WORK_DIR/browser.root','/spdsim');
SELECT count(*)=4 AND count(DISTINCT path)=4
FROM read_root('$WORK_DIR/browser.root')
WHERE path IN ('/spdsim/MCParticles','/spdsim/MCTracks','/spdsim/MCVertices','/auxiliary/event_id');
SELECT count(*)=1 AND min(run)=42
FROM read_root('$WORK_DIR/physical_split.root',dictionary := '$WORK_DIR/build/libTestEvent.so',path_prefix := '/spdsim/MCEvent',reader_mode := 'serialized');
SELECT count(*)=1 AND min(run)=7
FROM read_root('$WORK_DIR/physical_split.root',dictionary := '$WORK_DIR/build/libTestEvent.so',path_prefix := '/spdsim/MCTracks',reader_mode := 'serialized');
SELECT count(*)=1 AND bool_and(key_cycle=2 AND tree_entries=1 AND top_level_branch_count=3
    AND max_branch_depth>=1 AND compressed_bytes>0)
FROM root_describe('$WORK_DIR/browser.root','/',physical_metadata:=true) WHERE path='/spdsim';
SELECT count(*)=3 AND count(DISTINCT branch_name)=3 AND bool_and(branch_depth=1 AND parent_branch=''
    AND branch_class='TClonesArray' AND tree_entries=1 AND compressed_bytes>0)
    AND count(*) FILTER (WHERE clones_element_type='TNamed')=2
FROM root_describe('$WORK_DIR/browser.root','/spdsim',physical_metadata:=true);
SELECT count(*)=3 AND list(fUniqueID ORDER BY entry_id,fUniqueID)=[101,102,103]
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/spdsim/MCTracks',reader_mode:='serialized');
SELECT count(*)=2 AND list(fUniqueID ORDER BY entry_id)=[999,888]
FROM read_root('$VARIABLE_FIXTURE',path_prefix:='/spdsim/MCParticles',reader_mode:='serialized');
SQL
)"
if [[ "$BROWSE_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "ROOT multi-tree and physical branch identity regression: $BROWSE_RESULT" >&2
    exit 1
fi
echo '[OK] ROOT multi-tree browse, cycles, clone types and explicit branch identity' >&2

DOTTED_PHYSICAL_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 1 AND min(root_type) = 'UInt_t'
FROM root_describe('$WORK_DIR/browser.root', '/auxiliary')
WHERE path = '/auxiliary/EventInfoAuxDyn/runNumber';
SELECT count(*) = 1 AND min(runNumber) = 296939 AND min(entry_id) = 0
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/auxiliary/EventInfoAuxDyn');
SQL
)"
if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" :memory: \
    -c "SELECT * FROM read_root('$WORK_DIR/browser.root',path_prefix:='/auxiliary/EventInfoAuxDyn/runNumber');" \
    > "$WORK_DIR/dotted-scalar-selector.log" 2>&1; then
    echo "dotted scalar path was accepted" >&2
    exit 1
fi
grep -Fq 'must select an object or collection' "$WORK_DIR/dotted-scalar-selector.log"
if [[ "$DOTTED_PHYSICAL_RESULT" != $'true\ntrue' ]]; then
    echo "flat dotted ROOT branch regression: $DOTTED_PHYSICAL_RESULT" >&2
    exit 1
fi

NESTED_PHYSICAL_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 1 AND min(kind) = 'TREE'
FROM root_describe('$WORK_DIR/browser.root', '/nested')
WHERE path = '/nested/DecayTree';
SELECT count(*) = 1 AND min(root_type) = 'Float_t'
FROM root_describe('$WORK_DIR/browser.root', '/nested/DecayTree')
WHERE path = '/nested/DecayTree/B0_PT';
SELECT count(*) = 1 AND min(B0_PT) = 12.5 AND min(entry_id) = 0
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/nested/DecayTree');
SELECT count(*) = 1 AND min(B0_PT) = 12.5
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/nested/DecayTree') WHERE entry_id=0;
SQL
)"
if [[ "$NESTED_PHYSICAL_RESULT" != $'true\ntrue\ntrue\ntrue' ]]; then
    echo "nested ROOT TDirectory regression: $NESTED_PHYSICAL_RESULT" >&2
    exit 1
fi

REFS_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 1 AND bool_and(is_string AND NOT is_fixed_array)
FROM root_describe('$WORK_DIR/browser.root', '/Refs') WHERE name = 'Links';
SELECT count(*) = 4 AND list(Links ORDER BY entry_id) = ['/Rec', '/Trigger', '', '/Bhadron']
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Refs/Links');
SELECT count(*) = 1 AND min(entry_id) = 1
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Refs/Links') WHERE Links = '/Trigger';
SELECT count(*) = 4 AND sum(Keys) = 6
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Refs/Keys');
SELECT count(*) = 4 FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Refs/Links');
SELECT count(*) = 2 AND list(Links ORDER BY entry_id) = ['/Rec','']
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Refs/Links')
WHERE CAST(entry_id AS HUGEINT) IN (0,2,200,400,600,800,1000,1200);
SELECT count(*) = 1 AND min(Text) = 'normal'
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Strings');
SELECT count(*) = 3 AND sum(Bytes) = 6 AND min(Bytes_idx) = 0 AND max(Bytes_idx) = 2
FROM read_root('$WORK_DIR/browser.root', path_prefix := '/FixedChars/Bytes');
SQL
)"
if [[ "$REFS_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "branch-filled ROOT regression: $REFS_RESULT" >&2
    exit 1
fi
if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: -c "SELECT count(*) FROM read_root('$WORK_DIR/browser.root', path_prefix := '/Refs');" > "$WORK_DIR/refs-mismatch.log" 2>&1; then
    echo "inconsistent branch counts were accepted" >&2
    exit 1
fi
if ! grep -Fq "inconsistent branch entry counts" "$WORK_DIR/refs-mismatch.log"; then
    cat "$WORK_DIR/refs-mismatch.log" >&2
    exit 1
fi

COUNT_ONLY_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
EXPLAIN ANALYZE
SELECT count(*) FROM read_root(
    '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized',
    raw_validation_entries := 0
) WHERE entry_id < 3;
SQL
)"
COUNT_ONLY_SERIALIZED="$(profile_metric 'Serialized Entry Calls' <<<"$COUNT_ONLY_PROFILE" || true)"
COUNT_ONLY_FALLBACK="$(profile_metric 'Object Fallback Entries' <<<"$COUNT_ONLY_PROFILE" || true)"
if [[ -z "$COUNT_ONLY_SERIALIZED" || "$COUNT_ONLY_SERIALIZED" -lt 1 ||
      "$COUNT_ONLY_FALLBACK" != "0" ]]; then
    echo "serialized count-only ROOT scan used object fallback: $COUNT_ONLY_PROFILE" >&2
    exit 1
fi
echo "[OK] serialized count-only collection scan avoids redundant object reads" >&2

# End-to-end regression: 99, 100, 101 and 4099 values per ROOT entry.
# A 100-value serialized limit must never yield successful truncated scans.
cat > "$WORK_DIR/cursor-regression.sql" <<SQL
SELECT count(*) = 4399 AND sum(value) = 8413702 AND sum(header_idx) = 8413702
FROM read_root(
    '$WORK_DIR/cursor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/header',
    reader_mode := 'object'
);
SELECT count(*) = 4099 AND min(header_idx) = 0 AND max(header_idx) = 4098
       AND count(DISTINCT header_idx) = 4099
FROM read_root(
    '$WORK_DIR/cursor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/header',
    reader_mode := 'object'
) WHERE entry_id = 3;
SELECT count(*) = 4399 AND sum(value) = 8413702
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 0
       AND max(weights_idx) = 4098
FROM read_root(
    '$WORK_DIR/cursor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/weights',
    reader_mode := 'object'
);
SELECT count(*) = 4399 AND sum(value) = 8413702
FROM read_root(
    '$WORK_DIR/cursor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/weights',
    reader_mode := 'auto',
    raw_max_values_per_entry := 100
);
SELECT count(*) = 100 AND min(header_idx) = 0 AND max(header_idx) = 99
FROM read_root(
    '$WORK_DIR/cursor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/header',
    reader_mode := 'serialized',
    raw_max_values_per_entry := 100
) WHERE entry_id = 1;
LOAD parquet;
SELECT count(*) = 1 AND min(flattened_values) = 4399
FROM root_build_index(
    '$WORK_DIR/cursor.root',
    'Events',
    '/TestEvent/vecHit/weights/value',
    '$WORK_DIR/index_cursor',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'object',
    catalog_mode := 'sqlite',
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
) WHERE status = 'OK';
SELECT count(*) = 4399 AND sum(value) = 8413702 AND max(weights_idx) = 4098
FROM read_root_dataset(
    '$WORK_DIR/index_cursor',
    '/TestEvent/vecHit/weights/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'object'
);
SELECT count(*) = 8 AND sum(value) = 32756
FROM read_root_dataset(
    '$WORK_DIR/index_cursor',
    '/TestEvent/vecHit/weights/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'object'
) WHERE value > 4090;
SQL
CURSOR_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/cursor-regression.sql")"
if [[ "$(printf '%s\n' "$CURSOR_RESULT" | grep -xc true)" -ne 8 ]] ||
    printf '%s\n' "$CURSOR_RESULT" | grep -qv '^true$'; then
    echo "ROOT cursor regression failed: $CURSOR_RESULT" >&2
    exit 1
fi
if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    -c "SELECT count(*) FROM read_root('$WORK_DIR/cursor.root', dictionary := '$WORK_DIR/build/libTestEvent.so', path_prefix := '/TestEvent/vecHit/weights', reader_mode := 'serialized', raw_max_values_per_entry := 100);" >/dev/null 2>&1; then
    echo "ROOT cursor regression: serialized mode must reject values above its configured limit" >&2
    exit 1
fi
echo "[OK] ROOT cursor regression: 99/100/101, 4099-row resume, dataset and index" >&2

"$CXX_BIN" -std=c++20 -O2 \
    -I"$PROJECT_DIR/include" -I"$PROJECT_DIR/duckdb/src/include" \
    "$PROJECT_DIR/test/production/test_sparse_task_metadata.cpp" \
    -o "$WORK_DIR/build/test_sparse_task_metadata"
"$WORK_DIR/build/test_sparse_task_metadata"
echo "[OK] sparse basket tasks share immutable section metadata" >&2

"$CXX_BIN" -std=c++17 -O2 -I"$PROJECT_DIR/include" \
    "$PROJECT_DIR/test/production/test_root_index_schema.cpp" "$PROJECT_DIR/src/index/root_index_schema.cpp" \
    -o "$WORK_DIR/build/test_root_index_schema"
"$WORK_DIR/build/test_root_index_schema"
echo "[OK] stable ROOT index field IDs and physical types" >&2


"$CXX_BIN" -std=c++20 -O2 -pthread \
    -I"$PROJECT_DIR/include" -I"$PROJECT_DIR/duckdb/src/include" \
    "$PROJECT_DIR/test/production/test_direct_file_progress.cpp" \
    "$PROJECT_DIR/src/direct/root_direct_scheduler.cpp" "$PROJECT_DIR/src/core/root_text.cpp" \
    -o "$WORK_DIR/build/test_direct_file_progress"
"$WORK_DIR/build/test_direct_file_progress"
echo "[OK] direct file progress counts completed and pruned sources, not claims or failures" >&2

# In-process concurrency regression: independent DuckDB databases load ROOT
# and scan real dictionary-backed ROOT events from eight native threads.
"$CXX_BIN" -std=c++20 -O2 -pthread \
    -I"$PROJECT_DIR/duckdb/src/include" \
    "$FIXTURE_DIR/concurrent_root_load.cpp" \
    -L"$PROJECT_DIR/build/release/src" \
    -Wl,-rpath,"$PROJECT_DIR/build/release/src" \
    -lduckdb -ldl -o "$WORK_DIR/build/concurrent_root_load"
ROOT4DUCKDB_TEST_EXTENSION_PATH="${ROOT_EXTENSION:-}" \
    timeout -k 5s 180s "$WORK_DIR/build/concurrent_root_load" \
    "$WORK_DIR/data/a.root" "$WORK_DIR/build/libTestEvent.so" \
    "$WORK_DIR/build/concurrent-index"
echo "[OK] concurrent ROOT harness exited cleanly" >&2

mkdir -p "$WORK_DIR/index-interrupt-data"
for i in $(seq 1 1024); do
    ln "$WORK_DIR/data/a.root" "$WORK_DIR/index-interrupt-data/$i.root"
done
"$CXX_BIN" -std=c++20 -O2 -pthread \
    -I"$PROJECT_DIR/duckdb/src/include" \
    "$PROJECT_DIR/test/production/test_index_interrupt.cpp" \
    -L"$PROJECT_DIR/build/release/src" \
    -Wl,-rpath,"$PROJECT_DIR/build/release/src" \
    -lduckdb -ldl -o "$WORK_DIR/build/test_index_interrupt"
INDEX_INTERRUPT_EXTENSION="${ROOT_EXTENSION:-$PROJECT_DIR/build/release/extension/root/root.duckdb_extension}"
MALLOC_CHECK_=3 timeout -k 5s 60s "$WORK_DIR/build/test_index_interrupt" \
    "$INDEX_INTERRUPT_EXTENSION" "$WORK_DIR/index-interrupt-data/*.root" \
    "$WORK_DIR/build/libTestEvent.so" "$WORK_DIR/index-interrupt-output"
echo "[OK] ROOT index cancellation joins workers and leaves connection reusable" >&2

build_root_fixture "$FIXTURE_DIR" "$WORK_DIR/legacy-build" LegacyTestEvent make_legacy_fixture "$CXX_BIN" "$ROOT_CONFIG_BIN"
validate_fixture_runtime "$WORK_DIR/legacy-build/make_legacy_fixture"

if ! "$WORK_DIR/legacy-build/make_legacy_fixture" "$WORK_DIR/legacy/legacy.root"; then
    echo "legacy ROOT fixture generation failed" >&2
    exit 1
fi
if [[ ! -s "$WORK_DIR/legacy/legacy.root" ]]; then
    echo "legacy ROOT fixture was not created" >&2
    exit 1
fi
printf '%s\n' "$WORK_DIR/data/a.root" "$WORK_DIR/data/b.root" > "$WORK_DIR/data/two-files.list"

# Bind-only regression: EXPLAIN invokes table-function bind but must not
# materialize a ROOT entry or recursively discover the complete schema.
cat > "$WORK_DIR/direct-bind.sql" <<SQL
EXPLAIN
SELECT *
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
EXPLAIN
SELECT *
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/uv'
);
SQL
MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/direct-bind.sql" >/dev/null

# TestBase inherits TObject: its bookkeeping fields must not leak into
# physics-facing semantic discovery or into the automatic SELECT * schema.
cat > "$WORK_DIR/tobject-discovery.sql" <<SQL
LOAD parquet;
SELECT count(*) = 0
FROM root_describe(
    '$WORK_DIR/data/a.root',
    '/TestEvent',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE path IN ('/TestEvent/fUniqueID', '/TestEvent/fBits');
DESCRIBE SELECT *
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SQL
if ! MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/tobject-discovery.sql" > "$WORK_DIR/tobject-discovery.log" 2>&1; then
    echo "TObject semantic discovery failed" >&2
    cat "$WORK_DIR/tobject-discovery.log" >&2
    exit 1
fi
if [[ "$(head -n 1 "$WORK_DIR/tobject-discovery.log")" != "true" ]] ||
   grep -Eq '(^|,)(fUniqueID|fBits)(,|$)' "$WORK_DIR/tobject-discovery.log" ||
   ! grep -q '^run,' "$WORK_DIR/tobject-discovery.log"; then
    echo "TObject semantic discovery schema is incorrect" >&2
    cat "$WORK_DIR/tobject-discovery.log" >&2
    exit 1
fi

# A scalar relation projected only as entry_id still contains every event.
# An empty physical projection is not the end of the ROOT tree.
if ! ID_ONLY_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: 2>"$WORK_DIR/entry-id-only.log" <<SQL
SELECT count(*) = 3 AND sum(entry_id) = 3
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 5 AND sum(entry_id) = 4
FROM read_root(
    '$WORK_DIR/data/[ab].root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SQL
)"; then
    echo "entry_id-only ROOT scan failed" >&2
    cat "$WORK_DIR/entry-id-only.log" >&2
    exit 1
fi
if [[ "$(printf '%s\n' "$ID_ONLY_RESULT" | grep -xc true)" != 2 ]]; then
    echo "scalar entry_id-only projection lost ROOT events: $ID_ONLY_RESULT" >&2
    exit 1
fi

# Exercise repeated object reads using automatic caller-owned cleanup
# for objects created through a loaded ROOT dictionary.
cat > "$WORK_DIR/object-mode-repeat.sql" <<SQL
SELECT count(*) = 3 AND sum(run) = 303
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'object',
    path_prefix := '/TestEvent'
);
SQL
for iteration in 1 2 3 4 5 6 7 8 9 10; do
    if ! "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/object-mode-repeat.sql" \
        > "$WORK_DIR/object-mode-repeat.log" 2>&1; then
        echo "Repeated ROOT object-mode scan failed on iteration $iteration" >&2
        cat "$WORK_DIR/object-mode-repeat.log" >&2
        exit 1
    fi
    if ! grep -qx true "$WORK_DIR/object-mode-repeat.log"; then
        echo "Repeated ROOT object-mode scan returned unexpected data on iteration $iteration" >&2
        cat "$WORK_DIR/object-mode-repeat.log" >&2
        exit 1
    fi
done

cat > "$WORK_DIR/resolved-memory-access.sql" <<SQL
SELECT entry_id, vecHit_idx, u, kind, exact_id, exact_uid
FROM read_root('$WORK_DIR/data/ancestor.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit', reader_mode := 'object')
ORDER BY entry_id, vecHit_idx;
SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
FROM read_root('$WORK_DIR/data/ancestor.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov', reader_mode := 'object')
ORDER BY entry_id, vecHit_idx, params_idx, Cov_idx;
SQL
for contiguous_disabled in 0 1; do
    ROOT4DUCKDB_DISABLE_CONTIGUOUS_VECTOR="$contiguous_disabled" \
        "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: \
        < "$WORK_DIR/resolved-memory-access.sql" > "$WORK_DIR/resolved-memory-access-$contiguous_disabled.out"
done
test -s "$WORK_DIR/resolved-memory-access-0.out"
cmp "$WORK_DIR/resolved-memory-access-0.out" "$WORK_DIR/resolved-memory-access-1.out"
echo "[OK] resolved memory access preserves nested values and indices across vector/proxy access"

cat > "$WORK_DIR/direct-read.sql" <<SQL
LOAD parquet;
SELECT count(*) >= 10
       AND sum(CASE WHEN path = '/TestEvent/run' AND kind = 'PRIMITIVE' THEN 1 ELSE 0 END) = 1
       AND sum(CASE WHEN path = '/TestEvent/vecHit' AND kind = 'CONTAINER' THEN 1 ELSE 0 END) = 1
       AND sum(CASE WHEN path = '/TestEvent/point' AND kind = 'OBJECT' THEN 1 ELSE 0 END) = 1
       AS root_describe_next_level_ok
FROM root_describe(
    '$WORK_DIR/data/a.root',
    '/TestEvent',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT
    count(*) = 5
    AND abs(sum(u) - 53.0) < 0.00001
    AND sum(entry_id) = 2
    AND sum(vecHit_idx) = 6 AS direct_nested_read_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit'
);
SELECT count(*) = 5
       AND sum(run) = 704
       AND count(DISTINCT source_id) = 2
       AND count(DISTINCT source_path) = 2
       AND min(entry_id) = 0 AND max(entry_id) = 2 AS direct_glob_scalar_ok
FROM read_root(
    '$WORK_DIR/data/[ab].root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 9
       AND abs(sum(u) - 102.5) < 0.00001
       AND sum(entry_id) = 4
       AND sum(source_id) = 4 AS direct_glob_nested_ok
FROM read_root(
    '$WORK_DIR/data/[ab].root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit'
);
SELECT count(*) = 5
       AND sum(run) = 704
       AND count(DISTINCT source_id) = 2 AS direct_uri_list_ok
FROM read_root(
    '@$WORK_DIR/data/two-files.list',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 2
       AND sum(run) = 401
       AND min(source_id) = 1 AND max(source_id) = 1 AS direct_source_pruning_ok
FROM read_root(
    '$WORK_DIR/data/[ab].root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
)
WHERE source_id = 1;
SELECT count(*) = 2 AND sum(run) = 401 AS direct_filtered_file_transition_ok
FROM read_root(
    '$WORK_DIR/data/[ab].root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
)
WHERE run >= 200;
SELECT count(*) = 2 AND sum(run) = 202 AS direct_sparse_selection_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    entry_selection := '{"$WORK_DIR/data/a.root":{"entries":[2,0,2],"ranges":[[1,1]]}}');
SELECT count(*) = 1 AND sum(run) = 201 AS direct_sparse_multifile_ok
FROM read_root('$WORK_DIR/data/[ab].root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    entry_selection := '{"$WORK_DIR/data/b.root":{"entries":[1]}}');
SELECT count(*) = 2 AND sum(run) = 202 AS direct_sparse_in_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent') WHERE entry_id IN (0,2,200,400);
SELECT count(*) = 2 AND sum(run) = 202 AS direct_sparse_hugeint_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent') WHERE CAST(entry_id AS HUGEINT) IN (0,2,200,400);
SELECT count(*) = 1 AND sum(run) = 102 AS direct_sparse_intersection_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent', entry_selection := '{"$WORK_DIR/data/a.root":{"entries":[1,2]}}')
WHERE entry_id IN (0,2,200,400);
SELECT count(*) = 3 AND sum(run) = 402 AS direct_sparse_all_files_ok
FROM read_root('$WORK_DIR/data/[ab].root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent') WHERE entry_id IN (0,2,200,400);
SELECT count(*) = 2 AND sum(run) = 202 AS direct_sparse_list_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent') WHERE list_contains([0::HUGEINT,2,200,400],entry_id);
SELECT count(*) = 1 AND sum(run) = 102 AS direct_sparse_range_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent') WHERE CAST(entry_id AS HUGEINT) IN (-2,0,2,200,NULL) AND entry_id >= 1;
SELECT count(*) = 3 AND sum(run) = 303 AS direct_mixed_or_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent') WHERE entry_id IN (0,2,200) OR run = 101;
SELECT count(*) = 0 AS direct_empty_selection_ok
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent', entry_selection := '{}');
SELECT count(*) = 0 AS missing_path_is_safe
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/does_not_exist'
);
SELECT count(*) = 3 AND sum(run) = 303 AS direct_scalar_read_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 3 AND count(flags) = 3 AND min(flags) = 0 AND max(flags) = 2 AND sum(flags) = 3 AS direct_uchar_read_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 3 AND count(signed_code) = 3 AND min(signed_code) = -1 AND max(signed_code) = 1 AND sum(signed_code) = 0 AS direct_char_read_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 4 AND min(entry_id) = 0 AND max(entry_id) = 0 AS direct_filter_semantics_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit'
)
WHERE entry_id < 1;
SELECT count(*) = 9 AND min(vertex_idx) = 0 AND max(vertex_idx) = 2 AND sum(vertex) = 99 AS direct_fixed_array_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vertex'
);
SELECT count(*) = 18
       AND min(matrix_dim0_idx) = 0 AND max(matrix_dim0_idx) = 1
       AND min(matrix_dim1_idx) = 0 AND max(matrix_dim1_idx) = 2
       AND sum(matrix) = 225 AS direct_multidim_array_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/matrix'
);
SELECT count(*) = 3 AND min(inherited) = 9000 AND max(inherited) = 9002 AS direct_inherited_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SELECT count(*) = 6 AND abs(sum(key) - 9.0) < 0.00001 AS direct_map_key_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/mapScore'
);
SELECT count(*) = 6 AND abs(sum(value) - 607.5) < 0.00001 AS direct_map_value_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/mapScore'
);
SELECT count(*) = 6 AND sum(value) = 36 AS direct_set_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/setCode'
);
SELECT count(*) = 9 AND abs(sum(first) - 31.5) < 0.00001 AS direct_nested_pair_first_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/nestedPairs/value/value'
);
SELECT count(*) = 9 AND sum(second) = 1809 AS direct_nested_pair_second_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/nestedPairs/value/value'
);
-- Filter columns are evaluated inside read_root even when COUNT(*) projects
-- none of them. This also validates exact event-range clipping.
SELECT count(*) = 1 AS direct_filter_pushdown_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit'
)
WHERE entry_id = 2 AND u = 11;
SELECT count(*) = 3 AND sum(u) = 41 AND sum(kind) = 2
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 3 AS selected_sibling_decode_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
)
WHERE u > 10;
SELECT NOT EXISTS (
    SELECT entry_id, vecHit_idx, u, kind FROM read_root(
        '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized', raw_validation_entries := 2
    ) WHERE u > 10
    EXCEPT ALL
    SELECT entry_id, vecHit_idx, u, kind FROM read_root(
        '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'object'
    ) WHERE u > 10
) AND NOT EXISTS (
    SELECT entry_id, vecHit_idx, u, kind FROM read_root(
        '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'object'
    ) WHERE u > 10
    EXCEPT ALL
    SELECT entry_id, vecHit_idx, u, kind FROM read_root(
        '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized', raw_validation_entries := 2
    ) WHERE u > 10
) AS selected_validation_oracle_parity_ok;
SELECT count(*) = 3 AND sum(u) = 41 AND count(DISTINCT entry_id) = 2
       AS selected_entry_range_and_value_filter_ok
FROM read_root(
    '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized', raw_validation_entries := 2
)
WHERE entry_id >= 0 AND entry_id < 3 AND u > 10;
SELECT count(*) = 3 AND sum(u) = 41 AS selected_entry_set_and_value_filter_ok
FROM read_root(
    '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized', raw_validation_entries := 2
)
WHERE entry_id IN (0, 2) AND u > 10;
SELECT count(*) = 3 AND abs(sum(u) - 6.0) < 0.00001 AS serialized_direct_reader_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3
       AND abs(sum(u) - 6.0) < 0.00001
       AND sum(kind) = 1
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1
       AS serialized_multi_column_relation_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND abs(sum(u) - 6.0) < 0.00001 AS serialized_versioned_fixed_member_ok
FROM read_root(
    '$WORK_DIR/legacy/legacy.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
WITH
uncached AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized',
        tree_cache_bytes := 0,
        raw_validation_entries := 0
    )
    WHERE entry_id < 2
),
cached AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized',
        tree_cache_bytes := 67108864,
        raw_validation_entries := 0
    )
    WHERE entry_id < 2
)
SELECT (SELECT count(*) FROM uncached) > 0
       AND NOT EXISTS (SELECT * FROM uncached EXCEPT ALL SELECT * FROM cached)
       AND NOT EXISTS (SELECT * FROM cached EXCEPT ALL SELECT * FROM uncached)
       AS serialized_cache_range_equivalence_ok;
SELECT count(*) = 6
       AND abs(sum(uv) - 13.5) < 0.00001
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1
       AND min(uv_idx) = 0 AND max(uv_idx) = 1
       AS serialized_versioned_fixed_array_ok
FROM read_root(
    '$WORK_DIR/legacy/legacy.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/uv',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 5
       AND sum(value) = 30
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1
       AND min(refs_idx) = 0 AND max(refs_idx) = 1
       AS serialized_nested_primitive_vector_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/refs',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 6
       AND sum(value) = 312
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1
       AND min(labels_idx) = 0 AND max(labels_idx) = 1
       AS serialized_nested_set_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/labels',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND sum(kind) = 1 AS serialized_named_enum_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 12
       AND sum(value) = 78
       AND min(vecLayer_idx) = 0 AND max(vecLayer_idx) = 1
       AND min(groups_idx) = 0 AND max(groups_idx) = 1
       AND min(hits_idx) = 0 AND max(hits_idx) = 0
       AND min(refs_idx) = 0 AND max(refs_idx) = 1
       AS serialized_arbitrary_depth_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecLayer/groups/hits/refs',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND sum(run) = 303 AS serialized_split_scalar_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 18 AND abs(sum(matrix) - 225.0) < 0.00001 AS serialized_root_fixed_array_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/matrix',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND abs(sum(x) - 3003.0) < 0.00001 AS serialized_split_inline_object_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/point',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 2 AND abs(sum(x) - 2001.0) < 0.00001 AS serialized_member_inline_object_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/point',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 5 AND abs(sum(u) - 53.0) < 0.00001 AS serialized_split_vector_leaf_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND sum(big_signed) = 27021597764222982::HUGEINT AS serialized_int64_exact_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND sum(big_unsigned) = 27021597764225982::HUGEINT AS serialized_uint64_exact_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND abs(sum(compressed_float) - 6.75) < 0.01
       AND abs(min(compressed_float) - 1.25) < 0.01 AND abs(max(compressed_float) - 3.25) < 0.01 AS serialized_float16_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND abs(sum(compressed_double) - 303.375) < 0.01
       AND abs(min(compressed_double) - 100.125) < 0.01 AND abs(max(compressed_double) - 102.125) < 0.01 AS serialized_double32_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 2 AND sum(run) = 801 AS serialized_unsplit_root_scalar_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 2 AND abs(sum(x) - 2001.0) < 0.00001 AS serialized_unsplit_inline_object_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/point',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 12 AND abs(sum(matrix) - 90.0) < 0.00001 AS serialized_unsplit_fixed_array_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/matrix',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 4 AND abs(sum(key) - 4.0) < 0.00001 AS serialized_map_key_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/mapScore',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 4 AND abs(sum(value) - 1603.0) < 0.00001 AS serialized_map_value_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/mapScore',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 4 AND sum(value) = 22 AS serialized_set_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/setCode',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 6 AND abs(sum(first) - 18.0) < 0.00001 AS serialized_pair_first_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/nestedPairs/value/value',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 6 AND sum(second) = 1203 AS serialized_pair_second_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/nestedPairs/value/value',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 2 AND abs(sum(score) - 6002.0) < 0.00001 AS serialized_custom_member_ok
FROM read_root(
    '$WORK_DIR/data/packed.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/custom',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND sum(exact_id) = 27021597764222980::HUGEINT AS serialized_nested_int64_exact_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND sum(exact_uid) = 27021597764225980::HUGEINT AS serialized_nested_uint64_exact_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND abs(sum(compressed) - 6.0) < 0.01 AS serialized_nested_float16_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 3 AND abs(sum(compressed_wide) - 6.375) < 0.01 AS serialized_nested_double32_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 6 AND abs(sum(key) - 9.0) < 0.00001 AS serialized_split_map_key_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/mapScore',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 6 AND abs(sum(value) - 607.5) < 0.00001 AS serialized_split_map_value_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/mapScore',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 6 AND sum(value) = 36 AS serialized_split_set_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/setCode',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 9
       AND sum(value) = 3309
       AND min(header_idx) = 0
       AND max(header_idx) = 2
       AS serialized_top_level_primitive_vector_ok
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/header',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
-- Real nested vector<object>/vector<object>/fixed-array semantics. The
-- serialized decoder must produce the same flattened values and three indexes
-- as ROOT object traversal on an unsplit physical vecHit ancestor.
SELECT count(*) = 9 AND sum(Cov) = 27 AND max(Cov_idx) = 2
       AND min(params_idx) = 0 AND max(params_idx) = 0
       AS nested_fixed_serialized_default_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(*) = 9 AND sum(Cov) = 27 AND max(Cov_idx) = 2
       AS nested_fixed_object_oracle_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov',
    reader_mode := 'object'
);
SELECT count(*) = 3 AND sum(Cov) = 13 AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1 AND max(Cov_idx) = 2
       AS selected_deep_nested_decode_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov',
    reader_mode := 'serialized',
    raw_validation_entries := 2
)
WHERE Cov >= 4;
SELECT count(*) = 3 AND sum(Cov) = 13 AND min(vecHit_idx) = 0 AND max(Cov_idx) = 2
       AS selected_deep_nested_with_entry_filter_ok
FROM read_root(
    '$WORK_DIR/data/ancestor.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov',
    reader_mode := 'serialized', raw_validation_entries := 2
)
WHERE entry_id IN (0, 1) AND Cov >= 4;
SQL

# Behavioral result alone cannot identify a selected-subtree fallback. Assert
# the byte-offset decoder actually executes for the nested fixed-array fixture.
ROOT4DUCKDB_DEBUG=1 MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    > "$WORK_DIR/nested-fixed-path.csv" 2> "$WORK_DIR/nested-fixed-path.log" <<SQL
LOAD '$ROOT_EXTENSION';
SELECT sum(Cov)::BIGINT
FROM read_root(
    '$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SQL
if ! grep -Fxq "[ROOT4DUCKDB][LOAD] START: initializing extension v$(cat "$PROJECT_DIR/VERSION")" "$WORK_DIR/nested-fixed-path.log"; then
    echo "ROOT bootstrap build version diagnostic missing or incorrect" >&2
    exit 1
fi
if ! grep -Eq '^\[ROOT4DUCKDB\]\[LOAD\] Allocator: malloc=[^,]+, free=.+$' "$WORK_DIR/nested-fixed-path.log"; then
    echo "ROOT bootstrap allocator diagnostic missing" >&2
    cat "$WORK_DIR/nested-fixed-path.log" >&2
    exit 1
fi
if ! grep -qx '27' "$WORK_DIR/nested-fixed-path.csv"; then
    echo "nested fixed decoder failed its SQL value regression" >&2
    cat "$WORK_DIR/nested-fixed-path.csv" >&2
    exit 1
fi
if ! grep -Fq '[SERIALIZED.NESTED_FIXED_OFFSET] path=/TestEvent/vecHit/params/Cov' \
        "$WORK_DIR/nested-fixed-path.log"; then
    echo "nested fixed SQL passed but did not use the direct serialized offset decoder" >&2
    grep -E 'SERIALIZED\\.|ROOT_OBJECT_FALLBACK' "$WORK_DIR/nested-fixed-path.log" >&2 || true
    exit 1
fi
echo "[OK] nested fixed decoder selected byte-offset path, not ROOT scratch" >&2

# Dense serialized Cov indexes must retain the same full coordinates as the
# ROOT object oracle, including value and nested array index positions.
cat > "$WORK_DIR/nested-cov-dense-indices.sql" <<SQL
LOAD '$ROOT_EXTENSION';
WITH
object_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit/params/Cov',
        reader_mode := 'object'
    )
),
serialized_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit/params/Cov',
        reader_mode := 'serialized',
        raw_validation_entries := 0
    )
)
SELECT (SELECT count(*) FROM serialized_rows) = 9
       AND NOT EXISTS (SELECT * FROM object_rows EXCEPT ALL SELECT * FROM serialized_rows)
       AND NOT EXISTS (SELECT * FROM serialized_rows EXCEPT ALL SELECT * FROM object_rows);
SQL
NESTED_COV_DENSE_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/nested-cov-dense-indices.sql")"
if [[ "$NESTED_COV_DENSE_RESULT" != "true" ]]; then
    echo "dense serialized nested Cov indexes differ from ROOT object oracle: $NESTED_COV_DENSE_RESULT" >&2
    exit 1
fi
echo "[OK] dense nested Cov indexes match object oracle" >&2

cat > "$WORK_DIR/nested-cov-index-filter.sql" <<SQL
LOAD '$ROOT_EXTENSION';
CREATE TEMP TABLE oracle AS
SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
FROM read_root('$WORK_DIR/data/ancestor.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov', reader_mode := 'object');
CREATE TEMP TABLE actual AS
SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
FROM read_root('$WORK_DIR/data/ancestor.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov', reader_mode := 'serialized', raw_validation_entries := 0)
WHERE Cov_idx BETWEEN 0 AND 1;
SELECT (SELECT count(*) FROM actual) = 6
   AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM oracle WHERE Cov_idx BETWEEN 0 AND 1)
   AND NOT EXISTS (SELECT * FROM oracle WHERE Cov_idx BETWEEN 0 AND 1 EXCEPT ALL SELECT * FROM actual);
SQL
NESTED_COV_FILTER_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/nested-cov-index-filter.sql")"
if [[ "$NESTED_COV_FILTER_RESULT" != "true" ]]; then
    echo "nested structural index filter mismatch: $NESTED_COV_FILTER_RESULT" >&2
    exit 1
fi
NESTED_COV_FILTER_PROFILE="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD '$ROOT_EXTENSION';
EXPLAIN ANALYZE SELECT sum(Cov) FROM read_root('$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so', path_prefix := '/TestEvent/vecHit/params/Cov',
    reader_mode := 'serialized', raw_validation_entries := 0) WHERE Cov_idx BETWEEN 0 AND 1;
SQL
)"
if [[ "$(profile_metric 'Scalar Element Filter Rows' <<<"$NESTED_COV_FILTER_PROFILE")" != "0" ]]; then
    echo "nested structural filter was repeated per output element" >&2
    exit 1
fi
echo "[OK] nested structural index filter parity and no scalar recheck" >&2
if [[ "$(profile_metric 'Numeric Materialized Rows' <<<"$NESTED_COV_FILTER_PROFILE")" != "9" ]]; then
    echo "nested numeric transport row accounting mismatch" >&2
    exit 1
fi



DIRECT_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/direct-read.sql")"
DIRECT_EXPECTED="$(grep -Ec '^SELECT([[:space:]]|$)' "$WORK_DIR/direct-read.sql")"
DIRECT_PASSED="$(printf '%s\n' "$DIRECT_RESULT" | grep -c '^true$' || true)"
if [[ "$DIRECT_PASSED" -ne "$DIRECT_EXPECTED" ]] || \
        printf '%s\n' "$DIRECT_RESULT" | grep -qv '^true$'; then
    echo "unexpected direct semantic read result: passed=$DIRECT_PASSED expected=$DIRECT_EXPECTED" >&2
    printf '%s\n' "$DIRECT_RESULT" >&2
    exit 1
fi

SPARSE_DIRECT_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
EXPLAIN ANALYZE SELECT sum(run)
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent')
WHERE CAST(entry_id AS HUGEINT) IN (0,2,200,400,600,800,1000,1200,1400,1600,1800,2000);
SQL
)"
if [[ "$(profile_metric 'ROOT Entry Selection Skipped' <<<"$SPARSE_DIRECT_PROFILE" || true)" != "1" ]] ||
   [[ -z "$(profile_metric 'ROOT SQL Entry Intervals' <<<"$SPARSE_DIRECT_PROFILE" || true)" ]]; then
    echo "SQL sparse direct scan did not skip the unwanted entry: $SPARSE_DIRECT_PROFILE" >&2
    exit 1
fi
echo "[OK] sparse HUGEINT IN skips ROOT entries before decoding" >&2

for workers in 1 2; do
    ROOT_IO_LOG="$WORK_DIR/direct-sparse-root-io-$workers.err"
    ROOT_IO_RESULT="$(ROOT4DUCKDB_ROOT_IO_TIMING=1 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: 2>"$ROOT_IO_LOG" <<SQL
SET threads=4;
SET root_max_in_flight_files=$workers;
SELECT count(*)=3 AND sum(run)=402
FROM read_root('$WORK_DIR/data/[ab].root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent',
    entry_selection := '{"$WORK_DIR/data/a.root":{"entries":[0,2]},"$WORK_DIR/data/b.root":{"entries":[0]}}');
SQL
)"
    if [[ "$ROOT_IO_RESULT" != true ]] ||
       ! grep -Fq "reader=direct path=$WORK_DIR/data/a.root " "$ROOT_IO_LOG" ||
       ! grep -Fq "reader=direct path=$WORK_DIR/data/b.root " "$ROOT_IO_LOG"; then
        echo "sparse direct ROOT I/O diagnostic lifetime regression (workers=$workers): $ROOT_IO_RESULT" >&2
        cat "$ROOT_IO_LOG" >&2
        exit 1
    fi
done
echo "[OK] sparse direct ROOT I/O diagnostics finish before file close" >&2

for filter_case in entry_only value_filter; do
    condition="entry_id >= 0 AND entry_id < 3"
    if [[ "$filter_case" == value_filter ]]; then
        condition="$condition AND u > 9"
    fi
    STAGE_RESULT="$(ROOT4DUCKDB_READER_TIMING=1 MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" \
        -csv -noheader :memory: -c "EXPLAIN ANALYZE SELECT count(*) FROM read_root(
        '$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized',
        raw_validation_entries := 0) WHERE $condition;")"
    if [[ "$(profile_metric 'Scalar Element Filter Rows' <<<"$STAGE_RESULT")" != "0" ]]; then
        echo "selected ROOT rows were filtered again during output" >&2
        printf '%s\n' "$STAGE_RESULT" >&2
        exit 1
    fi
    if ! printf '%s\n' "$STAGE_RESULT" | python3 -c '
import re, sys
source = sys.stdin.read()
def wall(name):
    match = re.search(re.escape(name) + r" Wall Sum \(ms\):\D*(\d+(?:\.\d+)?)", source)
    return float(match.group(1)) if match else None
full = wall("Reader Full Decode")
predicate = wall("Reader Predicate Decode")
selected = wall("Reader Selected Decode")
materialize = wall("Reader Materialize")
compact = wall("Reader Compact")
emit = wall("Reader Emit")
if None in (full, predicate, selected, materialize, compact, emit):
    sys.exit(1)
case = sys.argv[1]
ok = (full > 0 and predicate == 0 and selected == 0) if case == "entry_only" else (full == 0 and predicate > 0)
sys.exit(0 if ok else 1)
' "$filter_case"; then
        echo "direct ROOT filter scope regression: $filter_case" >&2
        printf '%s\n' "$STAGE_RESULT" >&2
        exit 1
    fi
done
echo "[OK] entry-only predicates retain full decoding; track predicates select tracks" >&2

cat > "$WORK_DIR/direct-leaf-selector.sql" <<SQL
SELECT *
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/run'
);
SQL
if MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/direct-leaf-selector.sql" > "$WORK_DIR/direct-leaf-selector.log" 2>&1; then
    echo "primitive leaf unexpectedly remained a read_root relation selector" >&2
    exit 1
fi
if ! grep -q "must select an object or collection" "$WORK_DIR/direct-leaf-selector.log"; then
    echo "leaf-selector failure did not explain the object/collection contract" >&2
    cat "$WORK_DIR/direct-leaf-selector.log" >&2
    exit 1
fi

printf '%s\n' "$WORK_DIR/data/a.root" "$WORK_DIR/data/missing.root" > "$WORK_DIR/data/with-missing.list"
cat > "$WORK_DIR/direct-missing-input.sql" <<SQL
SELECT sum(run)
FROM read_root(
    '@$WORK_DIR/data/with-missing.list',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SQL
if MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/direct-missing-input.sql" > "$WORK_DIR/direct-missing-input.log" 2>&1; then
    echo "multi-file direct scan silently accepted an unavailable required input" >&2
    cat "$WORK_DIR/direct-missing-input.log" >&2
    exit 1
fi
if ! grep -q 'Required ROOT input is unavailable:.*missing.root' \
    "$WORK_DIR/direct-missing-input.log"; then
    echo "multi-file missing-input failure was not propagated" >&2
    cat "$WORK_DIR/direct-missing-input.log" >&2
    exit 1
fi

# Fail closed at bind time too: do not skip a missing first input while
# selecting a representative file for schema discovery.
printf '%s\n' "$WORK_DIR/data/missing.root" "$WORK_DIR/data/a.root" > "$WORK_DIR/data/first-missing.list"
cat > "$WORK_DIR/direct-first-missing.sql" <<SQL
SELECT sum(run)
FROM read_root(
    '@$WORK_DIR/data/first-missing.list',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent'
);
SQL
if MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/direct-first-missing.sql" > "$WORK_DIR/direct-first-missing.log" 2>&1; then
    echo "representative-file bind silently skipped a required missing ROOT input" >&2
    exit 1
fi
if ! grep -q 'Failed to open a required ROOT input.*' "$WORK_DIR/direct-first-missing.log"; then
    echo "representative-file bind error did not identify the missing required file" >&2
    cat "$WORK_DIR/direct-first-missing.log" >&2
    exit 1
fi

# The normal scan must select the contiguous std::vector<T> path, and disabling
# it must produce byte-for-byte identical SQL output through the proxy fallback.
ROOT4DUCKDB_DEBUG=1 ROOT4DUCKDB_DEBUG_VERBOSE=1 MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    > "$WORK_DIR/contiguous.csv" 2> "$WORK_DIR/contiguous.log" <<SQL
SELECT entry_id, vecHit_idx, u
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'object'
)
ORDER BY entry_id, vecHit_idx;
SQL
if ! grep -q '\[VECTOR.CONTIGUOUS\].*vector<TestHit>' "$WORK_DIR/contiguous.log"; then
    echo "contiguous vector path was not selected" >&2
    cat "$WORK_DIR/contiguous.log" >&2
    exit 1
fi
ROOT4DUCKDB_DISABLE_CONTIGUOUS_VECTOR=1 MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    > "$WORK_DIR/proxy-fallback.csv" <<SQL
SELECT entry_id, vecHit_idx, u
FROM read_root(
    '$WORK_DIR/data/a.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'object'
)
ORDER BY entry_id, vecHit_idx;
SQL
cmp "$WORK_DIR/contiguous.csv" "$WORK_DIR/proxy-fallback.csv"

PACKED_ARRAY_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 5 AND abs(sum(compressed) - 53) < 0.01 AND abs(sum(compressed_wide) - 53.625) < 0.01
FROM read_root('$WORK_DIR/data/a.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
               path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized', raw_validation_entries := 2);
SQL
)"
if [[ "$PACKED_ARRAY_RESULT" != "true" ]]; then
    echo "counted packed leaf serialized decode differs from ROOT object values: $PACKED_ARRAY_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/build-index.sql" <<SQL
LOAD parquet;
CREATE TEMP TABLE build_status AS
SELECT *
FROM root_build_index(
    '$WORK_DIR/data/[abc].root',
    'Events',
    '["/TestEvent/vecHit/u","/TestEvent/vecHit/compressed","/TestEvent/run"]',
    '$WORK_DIR/index',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    index_threads := 2,
    max_in_flight_files := 2,
    bloom_bytes := 64,
    allow_partial := false
);
SELECT count(*) AS indexed_files
FROM build_status
WHERE status = 'OK';
SQL

BUILD_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/build-index.sql")"
if [[ "$BUILD_RESULT" != "3" ]]; then
    echo "unexpected index build result: $BUILD_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/direct-parts-index.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/[abc].root',
    'Events',
    '["/TestEvent/vecHit/u","/TestEvent/vecHit/compressed","/TestEvent/run"]',
    '$WORK_DIR/index_direct_parts',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    index_threads := 2,
    max_in_flight_files := 2,
    allow_partial := false,
    resume := true
)
WHERE status = 'OK';
SQL
if ROOT4DUCKDB_TEST_FAIL_AFTER_ICEBERG_TABLE=files MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}"     -csv -noheader :memory: < "$WORK_DIR/direct-parts-index.sql"     >"$WORK_DIR/direct-parts-interrupted.out" 2>"$WORK_DIR/direct-parts-interrupted.err"; then
    echo "direct-part Iceberg failpoint unexpectedly succeeded" >&2
    exit 1
fi
DIRECT_PARTS_FAILED="$(find "$WORK_DIR/index_direct_parts/failed" -mindepth 1 -maxdepth 1 -type d -print -quit)"
if [[ -z "$DIRECT_PARTS_FAILED" || -e "$DIRECT_PARTS_FAILED/root_files.parquet" ||
      -e "$DIRECT_PARTS_FAILED/root_baskets.parquet" ||
      ! -s "$DIRECT_PARTS_FAILED/root_schemas.parquet" ||
      ! -s "$DIRECT_PARTS_FAILED/root_access_levels.parquet" ]]; then
    echo "sqlite build compacted passthrough metadata or missed DISTINCT metadata" >&2
    exit 1
fi
DIRECT_PART_BASKETS="$(find "$DIRECT_PARTS_FAILED/parts" -type f -path '*/segment-*/root_baskets.parquet' | wc -l)"
DIRECT_PART_FILES="$(find "$DIRECT_PARTS_FAILED/parts" -type f -path '*/segment-*/root_files.parquet' | wc -l)"
if [[ "$DIRECT_PART_BASKETS" -lt 1 || "$DIRECT_PART_FILES" != "$DIRECT_PART_BASKETS" ]]; then
    echo "invalid durable checkpoint part set for direct Iceberg publication" >&2
    exit 1
fi
for table in schemas access baskets generation_sources path_sources snapshots commits; do
    if ROOT4DUCKDB_TEST_FAIL_AFTER_ICEBERG_TABLE="$table" MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" \
        -bail -csv -noheader :memory: < "$WORK_DIR/direct-parts-index.sql" >"$WORK_DIR/fail-$table.out" 2>"$WORK_DIR/fail-$table.err"; then
        echo "Iceberg failpoint unexpectedly succeeded: $table" >&2
        exit 1
    fi
    grep -q "Test interruption after committed Iceberg table $table" "$WORK_DIR/fail-$table.err"
    if [[ "$table" != commits ]]; then
        if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail :memory: -c "LOAD parquet; SELECT count(*) FROM read_root_dataset('$WORK_DIR/index_direct_parts','/TestEvent/vecHit/u',dictionary := '$WORK_DIR/build/libTestEvent.so');" >"$WORK_DIR/visibility-$table.out" 2>"$WORK_DIR/visibility-$table.err"; then
            echo "Incomplete Iceberg generation became visible after $table" >&2
            exit 1
        fi
    fi
    echo "[OK] Iceberg interrupted publication after $table" >&2
done
for phase in inspecting restoring indexing compacting publishing; do
    if ! grep -Fq "[ROOT4DUCKDB][INDEX] phase=$phase" "$WORK_DIR/fail-commits.err"; then
        echo "index progress phase is missing before final commit: $phase" >&2
        cat "$WORK_DIR/fail-commits.err" >&2
        exit 1
    fi
done
direct_parts_commit_state() {
    "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: <<SQL
SELECT count(*), count(DISTINCT root_snapshot_id), min(state), min(root_snapshot_id)
FROM root_iceberg_metadata_scan('$WORK_DIR/index_direct_parts','commits',0,[]::VARCHAR[],[]::VARCHAR[]);
SELECT root_snapshot_id, table_name, iceberg_snapshot_id
FROM root_iceberg_metadata_scan('$WORK_DIR/index_direct_parts','snapshots',0,[]::VARCHAR[],[]::VARCHAR[])
ORDER BY root_snapshot_id, table_name, iceberg_snapshot_id;
SQL
}
DIRECT_PARTS_BEFORE="$(direct_parts_commit_state)"
if [[ "${DIRECT_PARTS_BEFORE%%$'\n'*}" != 1,1,COMMITTED,?* ]]; then
    echo "final Iceberg commit did not publish exactly one generation: $DIRECT_PARTS_BEFORE" >&2
    exit 1
fi
DIRECT_PARTS_RESUME="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/direct-parts-index.sql" 2>"$WORK_DIR/direct-parts-resume.err")"
if [[ "$DIRECT_PARTS_RESUME" != "3" ]]; then
    echo "direct-part Iceberg resume failed: $DIRECT_PARTS_RESUME" >&2
    exit 1
fi
for phase in inspecting completed; do
    if ! grep -Fq "[ROOT4DUCKDB][INDEX] phase=$phase" "$WORK_DIR/direct-parts-resume.err"; then
        echo "index progress phase is missing after committed retry: $phase" >&2
        cat "$WORK_DIR/direct-parts-resume.err" >&2
        exit 1
    fi
done
if grep -Eq 'phase=(restoring|indexing|compacting|publishing)' "$WORK_DIR/direct-parts-resume.err" ||
   [[ "$(direct_parts_commit_state)" != "$DIRECT_PARTS_BEFORE" ]]; then
    echo "retry after final Iceberg commit repeated work or changed committed snapshot mappings" >&2
    cat "$WORK_DIR/direct-parts-resume.err" >&2
    exit 1
fi
echo "[OK] committed Iceberg retry is a no-op with unchanged generation and snapshot mappings" >&2
PUBLISHED_BASKET_FILES="$(find "$WORK_DIR/index_direct_parts/warehouse/root_index/baskets/data" -type f -name '*.parquet' | wc -l)"
PUBLISHED_FILE_FILES="$(find "$WORK_DIR/index_direct_parts/warehouse/root_index/files/data" -type f -name '*.parquet' | wc -l)"
if [[ "$PUBLISHED_BASKET_FILES" -lt "$DIRECT_PART_BASKETS" || "$PUBLISHED_FILE_FILES" -lt "$DIRECT_PART_FILES" ]]; then
    echo "Iceberg partition publication lost durable checkpoint parts" >&2
    exit 1
fi
DIRECT_PARTS_READBACK="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) > 0
FROM read_root_dataset(
    '$WORK_DIR/index_direct_parts',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SQL
)"
if [[ "$DIRECT_PARTS_READBACK" != "true" ]]; then
    echo "direct-part Iceberg readback failed: $DIRECT_PARTS_READBACK" >&2
    exit 1
fi
PARTITION_PURITY="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) > 0 AND bool_and(n = 1) FROM (
    SELECT filename, count(DISTINCT column_id) AS n
    FROM read_parquet('$WORK_DIR/index_direct_parts/warehouse/root_index/baskets/data/*.parquet', filename=true)
    GROUP BY filename
);
SELECT count(*) > 0 AND bool_and(n = 1) FROM (
    SELECT filename, count(DISTINCT column_id) AS n
    FROM read_parquet('$WORK_DIR/index_direct_parts/warehouse/root_index/files/data/*.parquet', filename=true)
    GROUP BY filename
);
SQL
)"
if [[ "$PARTITION_PURITY" != $'true\ntrue' ]]; then
    echo "Mixed column_id values in an Iceberg partition file" >&2
    exit 1
fi
echo "[OK] Iceberg publishes partition-consistent parts without global recompaction" >&2
PARTITION_READBACK="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) > 0 FROM read_root_dataset('$WORK_DIR/index_direct_parts','/TestEvent/vecHit/u',dictionary := '$WORK_DIR/build/libTestEvent.so');
SELECT count(*) > 0 FROM read_root_dataset('$WORK_DIR/index_direct_parts','/TestEvent/vecHit/compressed',dictionary := '$WORK_DIR/build/libTestEvent.so');
SELECT list(value ORDER BY value) IS NOT DISTINCT FROM (SELECT list(run ORDER BY run) FROM read_root('$WORK_DIR/data/[abc].root',dictionary := '$WORK_DIR/build/libTestEvent.so',path_prefix := '/TestEvent')) AND count(*) > 0 FROM read_root_dataset('$WORK_DIR/index_direct_parts','/TestEvent/run',dictionary := '$WORK_DIR/build/libTestEvent.so');
SELECT row_count > 0 FROM root_dataset_stats('$WORK_DIR/index_direct_parts','/TestEvent/vecHit/u');
SQL
)"
if [[ "$PARTITION_READBACK" != $'true\ntrue\ntrue\ntrue' ]]; then
    echo "Iceberg partition-pruned ROOT readback failed: $PARTITION_READBACK" >&2
    exit 1
fi
echo "[OK] partition-pruned target and statistics reads" >&2
NATIVE_ICEBERG_READBACK="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: <<SQL
LOAD parquet;
WITH native AS (SELECT column_id, file_id, value_count, min_value, section_map FROM root_iceberg_metadata_scan('$WORK_DIR/index_direct_parts','baskets',0,[]::VARCHAR[],[]::VARCHAR[])),
raw AS (SELECT column_id, file_id, value_count, min_value, section_map FROM read_parquet('$WORK_DIR/index_direct_parts/warehouse/root_index/baskets/data/*.parquet'))
SELECT NOT EXISTS (SELECT * FROM native EXCEPT ALL SELECT * FROM raw) AND NOT EXISTS (SELECT * FROM raw EXCEPT ALL SELECT * FROM native);
SELECT count(*) = (SELECT count(*) FROM read_parquet('$WORK_DIR/index_direct_parts/warehouse/root_index/baskets/data/*.parquet'))
FROM root_iceberg_metadata_scan('$WORK_DIR/index_direct_parts','baskets',0,[]::VARCHAR[],[]::VARCHAR[]);
SELECT count(*) = 0 FROM root_iceberg_metadata_scan('$WORK_DIR/index_direct_parts','baskets',0,['missing-column-id'],[]::VARCHAR[]);
SQL
)"
if [[ "$NATIVE_ICEBERG_READBACK" != $'true\ntrue\ntrue' ]]; then
    echo "Native Iceberg Arrow reader parity, count, or empty partition failed: $NATIVE_ICEBERG_READBACK" >&2
    exit 1
fi
echo "[OK] native Iceberg Arrow reader projection, count and empty partition" >&2

SMALL_SECTION_MAP_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) = 0
FROM read_parquet('$WORK_DIR/index_direct_parts/warehouse/root_index/baskets/data/*.parquet')
WHERE uncompressed_size <= 16777215 AND section_map IS NOT NULL;
SQL
)"
if [[ "$SMALL_SECTION_MAP_RESULT" != "true" ]]; then
    echo "single-block ROOT baskets unexpectedly persisted section maps" >&2
    exit 1
fi

cat > "$WORK_DIR/compression-sections-build.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/compression_sections.root',
    'Events',
    '["/TestEvent/header/value"]',
    '$WORK_DIR/index_compression_sections',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    index_threads := 1,
    max_in_flight_files := 1,
    allow_partial := false
)
WHERE status = 'OK';
SELECT count(*) > 0 AND count(section_map) = 0
FROM read_parquet('$WORK_DIR/index_compression_sections/warehouse/root_index/baskets/data/*.parquet');
SQL
COMPRESSION_SECTION_BUILD="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/compression-sections-build.sql" 2>"$WORK_DIR/compression-sections-build.err")"
if [[ "$COMPRESSION_SECTION_BUILD" != $'1\ntrue' ]]; then
    echo "compressed-section index build failed: $COMPRESSION_SECTION_BUILD" >&2
    cat "$WORK_DIR/compression-sections-build.err" >&2
    exit 1
fi

cat > "$WORK_DIR/compression-sections-read.sql" <<SQL
LOAD parquet;
SELECT entry_id = 1 AND value = 7
FROM read_root_dataset(
    '$WORK_DIR/index_compression_sections',
    '/TestEvent/header/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE entry_id = 1
LIMIT 1;
SELECT entry_id = 0 AND value = 0
FROM read_root_dataset(
    '$WORK_DIR/index_compression_sections',
    '/TestEvent/header/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE entry_id = 0
LIMIT 1;
EXPLAIN ANALYZE
SELECT *
FROM read_root_dataset(
    '$WORK_DIR/index_compression_sections',
    '/TestEvent/header/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE entry_id = 1;
EXPLAIN ANALYZE
SELECT *
FROM read_root_dataset(
    '$WORK_DIR/index_compression_sections',
    '/TestEvent/header/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    row_limit := 1
)
WHERE entry_id = 0;
SQL
COMPRESSION_SECTION_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/compression-sections-read.sql" 2>"$WORK_DIR/compression-sections-read.err")"
if [[ "$(printf '%s\n' "$COMPRESSION_SECTION_RESULT" | head -n 2)" != $'true\ntrue' ]]; then
    echo "compressed-section read parity failed: $COMPRESSION_SECTION_RESULT" >&2
    cat "$WORK_DIR/compression-sections-read.err" >&2
    exit 1
fi
mapfile -t COMPRESSION_SECTION_METRICS < <(python3 -c '
import re
import sys
text = sys.stdin.read()
for label in ("Section Reads", "Object Fallback Files", "GetEntry Calls"):
    values = []
    for match in re.finditer(label, text):
        value = re.search(r"\d+", text[match.end():match.end() + 512], re.S)
        if value:
            values.append(value.group(0))
    print(label + "=" + ",".join(values))
' <<<"$COMPRESSION_SECTION_RESULT")
declare -A COMPRESSION_METRIC
for metric in "${COMPRESSION_SECTION_METRICS[@]}"; do
    COMPRESSION_METRIC["${metric%%=*}"]="${metric#*=}"
done
IFS=, read -r SECTION_INSIDE SECTION_BOUNDARY <<<"${COMPRESSION_METRIC["Section Reads"]}"
IFS=, read -r FALLBACK_INSIDE FALLBACK_BOUNDARY <<<"${COMPRESSION_METRIC["Object Fallback Files"]}"
IFS=, read -r GETENTRY_INSIDE GETENTRY_BOUNDARY <<<"${COMPRESSION_METRIC["GetEntry Calls"]}"
if [[ -z "${SECTION_INSIDE:-}" || -z "${SECTION_BOUNDARY:-}" || "$SECTION_INSIDE" != "0" || "$SECTION_BOUNDARY" != "0" ||
      "${FALLBACK_INSIDE:-x}" != "0" || "${FALLBACK_BOUNDARY:-x}" != "0" ||
      "${GETENTRY_INSIDE:-x}" != "0" || "${GETENTRY_BOUNDARY:-x}" != "0" ]]; then
    echo "disabled section reader used sections or object fallback" >&2
    printf 'section_reads=%s/%s fallback_files=%s/%s getentry=%s/%s\n' \
        "${SECTION_INSIDE:-missing}" "${SECTION_BOUNDARY:-missing}" \
        "${FALLBACK_INSIDE:-missing}" "${FALLBACK_BOUNDARY:-missing}" \
        "${GETENTRY_INSIDE:-missing}" "${GETENTRY_BOUNDARY:-missing}" >&2
    cat "$WORK_DIR/compression-sections-read.err" >&2
    exit 1
fi
if grep -Fq '[ROOT4DUCKDB][WARN][ROOT_OBJECT_FALLBACK] path=/TestEvent/header/value' \
        "$WORK_DIR/compression-sections-read.err"; then
    echo "compressed-section read emitted ROOT object fallback" >&2
    cat "$WORK_DIR/compression-sections-read.err" >&2
    exit 1
fi
if grep -Fq '[ROOT4DUCKDB][WARN][ROOT_OBJECT_FALLBACK] path=/TestEvent/header/value' \
        "$WORK_DIR/compression-sections-build.err"; then
    echo "[WARN] compressed-section index build used object fallback; read path remained serialized" >&2
fi
echo "[OK] section reads disabled; whole-basket serialized read parity" >&2
touch -r "$WORK_DIR/compression_sections.root" "$WORK_DIR/freshness-reference"
touch -m -d '+1 hour' "$WORK_DIR/compression_sections.root"
FRESHNESS_DEFAULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: -c "LOAD parquet; SELECT count(*) > 0 FROM read_root_dataset('$WORK_DIR/index_compression_sections','/TestEvent/header/value', dictionary := '$WORK_DIR/build/libTestEvent.so');")"
if [[ "$FRESHNESS_DEFAULT" != "true" ]]; then
    echo "default query unexpectedly rejected changed mtime" >&2
    exit 1
fi
if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail :memory: -c "LOAD parquet; SELECT count(*) FROM read_root_dataset('$WORK_DIR/index_compression_sections','/TestEvent/header/value', dictionary := '$WORK_DIR/build/libTestEvent.so', require_fresh_index := true);" >"$WORK_DIR/freshness.out" 2>"$WORK_DIR/freshness.err"; then
    echo "explicit freshness check accepted changed mtime" >&2
    exit 1
fi
grep -q 'ROOT file mtime changed after indexing' "$WORK_DIR/freshness.err"
touch -r "$WORK_DIR/freshness-reference" "$WORK_DIR/compression_sections.root"
echo "[OK] source freshness checking is opt-in" >&2
fingerprint_duckdb="$DUCKDB_BIN"
if [[ "$fingerprint_duckdb" == "$PROJECT_DIR/run-duckdb.sh" ]]; then
    fingerprint_duckdb="$PROJECT_DIR/build/release/duckdb"
fi
fingerprint_runtime="$WORK_DIR/build:$PROJECT_DIR/.deps/zlib-ng/lib:$PROJECT_DIR/.deps/iceberg-cpp/lib:$PROJECT_DIR/.deps/iceberg-cpp/lib64"
if LD_LIBRARY_PATH="$fingerprint_runtime:${LD_LIBRARY_PATH:-}" "$fingerprint_duckdb" "${DUCKDB_ARGS[@]}" -bail :memory: -c "LOAD parquet; SELECT count(*) FROM root_build_index('$WORK_DIR/compression_sections.root','Events','/TestEvent/header/value','$WORK_DIR/index_bad_fingerprint',dictionary := 'libTestEvent.so',catalog_mode := 'sqlite');" >"$WORK_DIR/fingerprint.out" 2>"$WORK_DIR/fingerprint.err"; then
    echo "Index accepted an unresolved dictionary content fingerprint" >&2
    exit 1
fi
if ! grep -Fq 'Cannot open file for content fingerprint: libTestEvent.so' "$WORK_DIR/fingerprint.err"; then
    echo "dictionary fingerprint test failed before checking content identity" >&2
    cat "$WORK_DIR/fingerprint.err" >&2
    exit 1
fi
echo "[OK] missing content fingerprint fails closed" >&2



BLOOM_FORMAT_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) > 0
       AND bool_and(substr(hex(bloom_filter), 1, 8) = '52344246')
       AND min(octet_length(bloom_filter)) >= 24
FROM read_parquet('$WORK_DIR/index/warehouse/root_index/baskets/data/*.parquet')
WHERE bloom_filter IS NOT NULL;
SQL
)"
if [[ "$BLOOM_FORMAT_RESULT" != "true" ]]; then
    echo "adaptive Bloom header/version check failed: $BLOOM_FORMAT_RESULT" >&2
    exit 1
fi

python3 "$PROJECT_DIR/scripts/production/discover_dataset.py" \
    --input "$WORK_DIR/data/[abc].root" \
    --output "$WORK_DIR/fixture-manifest.json" >/dev/null
EXPECTED_SOURCE_IDS="$(python3 - "$WORK_DIR/fixture-manifest.json" <<'PY2'
import json,sys
print("\n".join(sorted(row["source_id"] for row in json.load(open(sys.argv[1]))["files"])))
PY2
)"
ACTUAL_SOURCE_IDS="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT DISTINCT source_id
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
ORDER BY source_id;
SQL
)"
if [[ "$ACTUAL_SOURCE_IDS" != "$EXPECTED_SOURCE_IDS" ]]; then
    echo "Python discovery source_id differs from C++ FileId" >&2
    diff -u <(printf '%s\n' "$EXPECTED_SOURCE_IDS") <(printf '%s\n' "$ACTUAL_SOURCE_IDS") >&2 || true
    exit 1
fi

cat > "$WORK_DIR/build-scalar-index.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/a.root',
    'Events',
    '/TestEvent/run',
    '$WORK_DIR/index_scalar',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
)
WHERE status = 'OK';
CREATE TEMP MACRO current_root_snapshot() AS (
    SELECT arg_max(root_snapshot_id, committed_at_ns)
    FROM read_parquet('$WORK_DIR/index_scalar/warehouse/root_index/commits/data/*.parquet')
);
SELECT count(*) = 3 AND min(value) = 100 AND max(value) = 102 AND sum(value) = 303
FROM read_root_dataset(
    '$WORK_DIR/index_scalar',
    '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(*) = 1
       AND count(index_signature) = 1
       AND min(index_signature) = ''
FROM read_parquet('$WORK_DIR/index_scalar/warehouse/root_index/schemas/data/*.parquet', filename = true)
WHERE logical_path = '/TestEvent/run'
  AND filename LIKE '%' || current_root_snapshot() || '-%';
SELECT count(*) = 1
       AND min(min_value) = 100
       AND max(max_value) = 102
       AND min(physical_offset) > 0
       AND min(compressed_size) > 0
       AND min(uncompressed_size) > 0
FROM read_parquet('$WORK_DIR/index_scalar/warehouse/root_index/baskets/data/*.parquet', filename = true)
WHERE filename LIKE '%' || current_root_snapshot() || '-%';
SQL

SCALAR_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/build-scalar-index.sql")"
if [[ "$SCALAR_RESULT" != $'1\ntrue\ntrue\ntrue' ]]; then
    echo "unexpected scalar index result: $SCALAR_RESULT" >&2
    exit 1
fi

SPARSE_DATASET_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) = 2 AND sum(value) = 202
FROM read_root_dataset('$WORK_DIR/index_scalar', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so')
WHERE CAST(entry_id AS HUGEINT) IN (0,2,200,400,600,800,1000,1200,1400,1600,1800,2000);
EXPLAIN ANALYZE SELECT sum(value)
FROM read_root_dataset('$WORK_DIR/index_scalar', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so')
WHERE CAST(entry_id AS HUGEINT) IN (0,2,200,400,600,800,1000,1200,1400,1600,1800,2000);
SQL
)"
if [[ "$(head -n 1 <<<"$SPARSE_DATASET_RESULT")" != true ]] ||
   [[ "$(profile_metric 'Processed Entries' <<<"$SPARSE_DATASET_RESULT" || true)" != "2" ]] ||
   [[ "$(profile_metric 'Skipped ROOT Entries' <<<"$SPARSE_DATASET_RESULT" || true)" != "1" ]]; then
    echo "SQL sparse indexed scan failed parity or physical entry pruning: $SPARSE_DATASET_RESULT" >&2
    exit 1
fi
echo "[OK] indexed and direct sparse SQL entry pruning preserve the same result" >&2
SCALAR_EVENT_BOUNDS="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT min(event_fk),max(event_fk)
FROM read_root_dataset('$WORK_DIR/index_scalar','/TestEvent/run',dictionary := '$WORK_DIR/build/libTestEvent.so');
SQL
)"
IFS=, read -r FIRST_EVENT LAST_EVENT <<< "$SCALAR_EVENT_BOUNDS"
if [[ ! "$FIRST_EVENT" =~ ^[0-9]+$ || ! "$LAST_EVENT" =~ ^[0-9]+$ ]]; then
    echo "cannot resolve indexed event coordinates: $SCALAR_EVENT_BOUNDS" >&2
    exit 1
fi
SPARSE_EVENT_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 2 AND sum(value) = 202
FROM read_root_dataset('$WORK_DIR/index_scalar','/TestEvent/run',dictionary := '$WORK_DIR/build/libTestEvent.so')
WHERE CAST(event_fk AS HUGEINT) IN ($FIRST_EVENT,$LAST_EVENT);
EXPLAIN ANALYZE SELECT sum(value)
FROM read_root_dataset('$WORK_DIR/index_scalar','/TestEvent/run',dictionary := '$WORK_DIR/build/libTestEvent.so')
WHERE CAST(event_fk AS HUGEINT) IN ($FIRST_EVENT,$LAST_EVENT);
SQL
)"
if [[ "$(head -n 1 <<<"$SPARSE_EVENT_RESULT")" != true ]] ||
   [[ "$(profile_metric 'Processed Entries' <<<"$SPARSE_EVENT_RESULT" || true)" != "2" ]]; then
    echo "sparse global event coordinates failed parity or pruning: $SPARSE_EVENT_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/query.sql" <<SQL
LOAD parquet;
WITH actual AS (
    SELECT event_fk, vecHit_idx, value
    FROM read_root_dataset(
        '$WORK_DIR/index',
        '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        coalesce_gap_bytes := 65536
    )
    WHERE value > 10 AND NOT isnan(value)
), expected(event_fk, vecHit_idx, value) AS (
    VALUES
        (0::UBIGINT, 1::INTEGER, 12.0::DOUBLE),
        (0::UBIGINT, 3::INTEGER, 18.0::DOUBLE),
        (2::UBIGINT, 0::INTEGER, 11.0::DOUBLE),
        (3::UBIGINT, 1::INTEGER, 20.0::DOUBLE),
        (4::UBIGINT, 1::INTEGER, 10.5::DOUBLE)
), difference AS (
    (SELECT * FROM actual EXCEPT SELECT * FROM expected)
    UNION ALL
    (SELECT * FROM expected EXCEPT SELECT * FROM actual)
)
SELECT
    (SELECT count(*) FROM actual) AS rows_found,
    (SELECT sum(value) FROM actual) AS value_sum,
    (SELECT sum(event_fk) FROM actual) AS event_fk_sum,
    (SELECT sum(vecHit_idx) FROM actual) AS vec_idx_sum,
    (SELECT count(*) FROM difference) AS differences,
    (SELECT count(*)
       FROM read_root_dataset(
           '$WORK_DIR/index', '/TestEvent/vecHit/u',
           dictionary := '$WORK_DIR/build/libTestEvent.so'
       )
      WHERE value > 10 AND NOT isnan(value)) AS count_projection_pushdown,
    (SELECT sum(event_fk)
       FROM read_root_dataset(
           '$WORK_DIR/index', '/TestEvent/vecHit/u',
           dictionary := '$WORK_DIR/build/libTestEvent.so'
       )
      WHERE value > 10 AND NOT isnan(value)) AS hidden_filter_column,
    (SELECT count(*)
       FROM read_root_dataset(
           '$WORK_DIR/index', '/TestEvent/vecHit/u',
           dictionary := '$WORK_DIR/build/libTestEvent.so'
       )
      WHERE isnan(value)) AS nan_rows,
    (SELECT count(*)
       FROM read_root_dataset(
           '$WORK_DIR/index', '/TestEvent/vecHit/u',
           dictionary := '$WORK_DIR/build/libTestEvent.so'
       )
      WHERE value > 10) AS duckdb_nan_ordering,
    (SELECT count(*)
       FROM read_root_dataset(
           '$WORK_DIR/index', '/TestEvent/vecHit/u',
           dictionary := '$WORK_DIR/build/libTestEvent.so'
       )
      WHERE value = 0.1) AS float_literal_bloom;
SQL

QUERY_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/query.sql")"
if [[ "$QUERY_RESULT" != "5,71.5,9,6,0,5,9,1,6,1" ]]; then
    echo "unexpected scan result: $QUERY_RESULT" >&2
    exit 1
fi


cat > "$WORK_DIR/structural-filter.sql" <<SQL
LOAD parquet;
SET threads=1;
CREATE TEMP TABLE structural_oracle AS
SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'object');
SQL
for condition in 'vecHit_idx = 1' 'vecHit_idx IN (0, 3)' 'vecHit_idx BETWEEN 1 AND 2' \
                 'vecHit_idx NOT IN (0, 2)' 'vecHit_idx < 0' \
                 'vecHit_idx >= 2 AND vecHit_idx <= 3' \
                 '(vecHit_idx = 0 OR vecHit_idx = 2)' \
                 'vecHit_idx = 2 AND value > 0' 'vecHit_idx IS NULL' \
                 'vecHit_idx IS NOT NULL' '(vecHit_idx = 0 OR value > 10)' \
                 'value > vecHit_idx + 10'; do
    cat >> "$WORK_DIR/structural-filter.sql" <<SQL
SELECT NOT EXISTS (
    SELECT event_fk, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
        raw_validation_entries := 0)
    WHERE $condition
    EXCEPT ALL
    SELECT event_fk, vecHit_idx, value FROM structural_oracle WHERE $condition
) AND NOT EXISTS (
    SELECT event_fk, vecHit_idx, value FROM structural_oracle WHERE $condition
    EXCEPT ALL
    SELECT event_fk, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
        raw_validation_entries := 0)
    WHERE $condition
);
SQL
done
cat >> "$WORK_DIR/structural-filter.sql" <<SQL
CREATE TEMP TABLE matching_oracle AS
SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_validation_entries := 0,
    path_predicates := '[{"path":"/TestEvent/vecHit/u","op":">","value":10,"quantifier":"matching"}]');
SELECT NOT EXISTS (
    SELECT event_fk, vecHit_idx, value FROM read_root_dataset(
        '$WORK_DIR/index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
        raw_validation_entries := 0,
        path_predicates := '[{"path":"/TestEvent/vecHit/u","op":">","value":10,"quantifier":"matching"}]')
    WHERE vecHit_idx IN (1, 3)
    EXCEPT ALL
    SELECT event_fk, vecHit_idx, value FROM matching_oracle WHERE vecHit_idx IN (1, 3)
) AND NOT EXISTS (
    SELECT event_fk, vecHit_idx, value FROM matching_oracle WHERE vecHit_idx IN (1, 3)
    EXCEPT ALL
    SELECT event_fk, vecHit_idx, value FROM read_root_dataset(
        '$WORK_DIR/index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
        raw_validation_entries := 0,
        path_predicates := '[{"path":"/TestEvent/vecHit/u","op":">","value":10,"quantifier":"matching"}]')
    WHERE vecHit_idx IN (1, 3)
);
SQL
STRUCTURAL_FILTER_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/structural-filter.sql")"
if [[ $(grep -c '^true$' <<< "$STRUCTURAL_FILTER_RESULT") -ne 13 || $(grep -c '^false$' <<< "$STRUCTURAL_FILTER_RESULT") -ne 0 ]]; then
    echo "structural SQL pushdown differs from ROOT object/matching oracle: $STRUCTURAL_FILTER_RESULT" >&2
    exit 1
fi


cat > "$WORK_DIR/join-column-lifetime.sql" <<SQL
LOAD parquet;
SET threads=1;
CREATE TEMP VIEW join_hits AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized')
WHERE event_fk = 3;
CREATE TEMP VIEW join_wires AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/compressed',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized')
WHERE event_fk = 3;
SELECT count(*) = 2 FROM
    (SELECT event_fk, vecHit_idx FROM join_hits) h
    JOIN (SELECT event_fk, vecHit_idx FROM join_wires) w USING(event_fk, vecHit_idx);
SELECT count(*) = 2 AND sum(h.value) = 29 FROM
    join_hits h JOIN (SELECT event_fk, vecHit_idx FROM join_wires) w USING(event_fk, vecHit_idx);
SELECT count(*) = 2 AND sum(w.value) = (SELECT sum(value) FROM join_wires) FROM
    (SELECT event_fk, vecHit_idx FROM join_hits) h JOIN join_wires w USING(event_fk, vecHit_idx);
SELECT count(*) = 2 AND sum(h.value) = 29 AND sum(w.value) = (SELECT sum(value) FROM join_wires) FROM
    join_hits h JOIN join_wires w USING(event_fk, vecHit_idx);
WITH h AS MATERIALIZED (SELECT * FROM join_hits),
     w AS MATERIALIZED (SELECT * FROM join_wires),
     expected AS (SELECT h.event_fk, h.vecHit_idx, h.value AS u, w.value AS compressed
                  FROM h JOIN w USING(event_fk, vecHit_idx)),
     actual AS (SELECT h.event_fk, h.vecHit_idx, h.value AS u, w.value AS compressed
                FROM join_hits h JOIN join_wires w USING(event_fk, vecHit_idx))
SELECT (SELECT count(*) FROM expected) = 2
   AND NOT EXISTS (SELECT * FROM expected EXCEPT ALL SELECT * FROM actual)
   AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM expected);
SQL
JOIN_LIFETIME_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/join-column-lifetime.sql")"
if [[ "$JOIN_LIFETIME_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "two-key indexed JOIN changes after value projection: $JOIN_LIFETIME_RESULT" >&2
    exit 1
fi
echo "[OK] two-key indexed HASH_JOIN preserves projected payloads" >&2

cat > "$WORK_DIR/resource-limits.sql" <<SQL
LOAD parquet;
SET threads=4;
SET root_max_in_flight_files=1;
SELECT count(value) > 0 FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized', max_open_files := 4);
SQL
RESOURCE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/resource-limits.sql" 2> "$WORK_DIR/resource-limits.err")"
if [[ "$RESOURCE_RESULT" != true ]] || ! grep -q 'RESOURCE_LIMIT.*operation=dataset.*root_file_cap=1.*operation_file_cap=4.*effective_workers=1' "$WORK_DIR/resource-limits.err"; then
    echo "ROOT resource limit diagnostic regression failed" >&2
    exit 1
fi
cat > "$WORK_DIR/resource-budget.sql" <<SQL
LOAD parquet;
SELECT count(value) FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    memory_budget_bytes := 1, estimated_reader_bytes := 2);
SQL
if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail :memory: < "$WORK_DIR/resource-budget.sql" > "$WORK_DIR/resource-budget.out" 2>&1; then
    echo "ROOT accepted insufficient reader budget" >&2
    exit 1
fi
grep -q 'cannot admit one estimated worker' "$WORK_DIR/resource-budget.out"
echo "[OK] ROOT resource conflicts are explicit and impossible reader budgets fail" >&2

cat > "$WORK_DIR/structural-join-affinity.sql" <<SQL
LOAD parquet;
SET threads=4;
CREATE TEMP VIEW affinity_h AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized');
CREATE TEMP VIEW affinity_w AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/compressed',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized');
CREATE TEMP TABLE affinity_expected AS
WITH h AS MATERIALIZED (SELECT * FROM affinity_h), w AS MATERIALIZED (SELECT * FROM affinity_w)
SELECT h.event_fk,h.vecHit_idx,h.value AS u,w.value AS compressed FROM h JOIN w USING(event_fk,vecHit_idx);
CREATE TEMP TABLE affinity_actual AS
SELECT h.event_fk,h.vecHit_idx,h.value AS u,w.value AS compressed FROM affinity_h h JOIN affinity_w w USING(event_fk,vecHit_idx);
SELECT (SELECT count(*) FROM affinity_expected)>0
   AND NOT EXISTS (SELECT * FROM affinity_expected EXCEPT ALL SELECT * FROM affinity_actual)
   AND NOT EXISTS (SELECT * FROM affinity_actual EXCEPT ALL SELECT * FROM affinity_expected);
SQL
AFFINITY_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/structural-join-affinity.sql")"
if [[ "$AFFINITY_RESULT" != true ]]; then
    echo "unfiltered structural join affinity parity regression: $AFFINITY_RESULT" >&2
    exit 1
fi
cat >> "$WORK_DIR/structural-join-affinity.sql" <<SQL
SELECT count(*) FROM affinity_expected;
EXPLAIN (ANALYZE, FORMAT JSON) SELECT count(*), sum(hash(h.value,w.value))
FROM affinity_h h JOIN affinity_w w USING(event_fk,vecHit_idx);
SET threads=1;
EXPLAIN (ANALYZE, FORMAT JSON) SELECT count(*), sum(hash(h.value,w.value))
FROM affinity_h h JOIN affinity_w w USING(event_fk,vecHit_idx);
SET threads=4;
EXPLAIN (ANALYZE, FORMAT JSON)
SELECT event_fk, sum(v) FROM (
    SELECT h.event_fk, hash(h.value,w.value) AS v
    FROM affinity_h h JOIN affinity_w w USING(event_fk,vecHit_idx)
    UNION ALL
    SELECT event_fk, hash(value) FROM affinity_h
) GROUP BY event_fk;
SQL
ROOT4DUCKDB_ROOT_IO_TIMING=1 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: \
    < "$WORK_DIR/structural-join-affinity.sql" > "$WORK_DIR/structural-join-affinity.out" 2> "$WORK_DIR/structural-join-affinity.err"
python3 - "$WORK_DIR/structural-join-affinity.out" "$WORK_DIR/structural-join-affinity.err" <<'PY'
import collections, json, re, sys

def joins(node):
    if isinstance(node, dict):
        info = node.get("extra_info", {})
        if isinstance(info, dict) and "ROOT join file groups" in info:
            yield node
        for value in node.values():
            yield from joins(value)
    elif isinstance(node, list):
        for value in node:
            yield from joins(value)

with open(sys.argv[1]) as f:
    parity = f.readline().strip()
    assert parity == "true", parity
    expected = int(f.readline())
    raw = f.read().lstrip()
# The DuckDB 2.0 EXPLAIN renderer writes raw JSON even in CSV mode.
decoder = json.JSONDecoder()
profiles = []
while raw:
    profile, end = decoder.raw_decode(raw)
    profiles.append(profile)
    raw = raw[end:].lstrip()
assert len(profiles) == 3, len(profiles)
groups = []
for profile in profiles:
    matches = list(joins(profile))
    assert len(matches) == 1, matches
    node = matches[0]
    info = node["extra_info"]
    assert "ROOT joined rows" not in info and "ROOT join opened files" not in info, info
    actual = node.get("intermediate_rows", node.get("operator_cardinality"))
    assert actual == expected, (actual, expected)
    groups.append(int(info["ROOT join file groups"]))
assert groups[0] > 0 and groups == [groups[0]] * 3, groups
with open(sys.argv[2]) as f:
    paths = re.findall(r"\[ROOT4DUCKDB\]\[ROOT_IO\].*?reader=join path=(.*?) read_calls=", f.read())
counts = collections.Counter(paths)
assert len(counts) == groups[0] and all(n == 4 for n in counts.values()), counts
PY
echo "[OK] structural join file affinity and native cardinality, including UNION aggregation" >&2

STRUCTURAL_PREFIX_RESULT="$(ROOT4DUCKDB_READER_TIMING=1 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SET threads=4;
CREATE TEMP VIEW prefix_hits AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized');
CREATE TEMP VIEW prefix_runs AS SELECT event_fk, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized');
CREATE TEMP TABLE prefix_expected AS
WITH h AS MATERIALIZED (SELECT * FROM prefix_runs), w AS MATERIALIZED (SELECT * FROM prefix_hits)
SELECT h.event_fk,w.vecHit_idx,h.value AS run_value,w.value AS hit_value FROM h JOIN w USING(event_fk);
CREATE TEMP TABLE prefix_actual AS
SELECT h.event_fk,w.vecHit_idx,h.value AS run_value,w.value AS hit_value FROM prefix_runs h JOIN prefix_hits w USING(event_fk);
SELECT EXISTS (SELECT event_fk FROM prefix_expected GROUP BY event_fk HAVING count(*) > 1)
   AND NOT EXISTS (SELECT * FROM prefix_expected EXCEPT ALL SELECT * FROM prefix_actual)
   AND NOT EXISTS (SELECT * FROM prefix_actual EXCEPT ALL SELECT * FROM prefix_expected);
EXPLAIN ANALYZE SELECT count(*),sum(hash(h.value,w.value))
FROM prefix_runs h JOIN prefix_hits w USING(event_fk);
SQL
)"
if [[ "$(head -n 1 <<<"$STRUCTURAL_PREFIX_RESULT")" != true ]] || ! grep -q 'ROOT_STRUCTURAL_JOIN' <<< "$STRUCTURAL_PREFIX_RESULT" ||
   ! grep -q 'Reader Join Prepare' <<< "$STRUCTURAL_PREFIX_RESULT"; then
    echo "structural prefix join lost duplicate-key pairs or was not selected: $STRUCTURAL_PREFIX_RESULT" >&2
    exit 1
fi
echo "[OK] structural prefix join preserves duplicate-key multiplicity" >&2

cat > "$WORK_DIR/structural-aggregate.sql" <<SQL
LOAD parquet;
SET threads=4;
SET root_structural_aggregate='off';
CREATE TEMP VIEW group_hits AS SELECT event_fk,vecHit_idx,value
FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',reader_mode := 'serialized');
CREATE TEMP VIEW group_wires AS SELECT event_fk,vecHit_idx,value
FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/compressed',
    dictionary := '$WORK_DIR/build/libTestEvent.so',reader_mode := 'serialized');
CREATE TEMP VIEW group_query AS
SELECT event_id AS event_key,count(*) AS n,count(CASE WHEN vecHit_idx%2=0 THEN value END) AS nc,
       sum(vecHit_idx::HUGEINT) AS s,avg(vecHit_idx::DOUBLE) AS a,
       min(vecHit_idx) AS lo,max(vecHit_idx) AS hi,bit_or(vecHit_idx::UBIGINT) AS m,
       bit_or(1::UHUGEINT << (vecHit_idx%128)::UHUGEINT) AS wide_mask,
       count(*) FILTER(WHERE vecHit_idx%2=1) AS nf,
       sum(vecHit_idx::HUGEINT) FILTER(WHERE vecHit_idx<0) AS sn
FROM (SELECT event_fk AS event_id,vecHit_idx,value FROM group_hits) h
GROUP BY event_id;
CREATE TEMP VIEW group_join_query AS
SELECT h.event_fk,count(*) AS n,sum(h.vecHit_idx::HUGEINT) AS s,
       min(w.value) AS lo,max(w.value) AS hi,bit_or(h.vecHit_idx::UBIGINT) AS m
FROM group_hits h JOIN group_wires w USING(event_fk,vecHit_idx) GROUP BY h.event_fk;
CREATE TEMP VIEW group_mixed_payload AS
WITH hits AS (
    SELECT h.event_fk,CASE WHEN h.value>0 THEN 1 ELSE 0 END AS plane,
           w.vecHit_idx IS DISTINCT FROM 0 AS bd,
           CASE WHEN w.value BETWEEN 0 AND 31 THEN 1::UINTEGER << w.value::INTEGER ELSE 0::UINTEGER END AS mask
    FROM group_hits h JOIN group_wires w USING(event_fk,vecHit_idx)
), grouped AS (
    SELECT event_fk,bit_or(CASE WHEN plane=1 THEN mask::UHUGEINT << 32 ELSE 0::UHUGEINT END) AS m,
           count(*)::UBIGINT AS n,count(*) FILTER(WHERE NOT bd)::UBIGINT AS good
    FROM hits GROUP BY event_fk
)
SELECT event_fk,((m >> 32) & 4294967295)::UINTEGER AS decoded,n,good FROM grouped;
CREATE TEMP VIEW group_cursor AS
SELECT event_fk,count(*) AS n,sum(value::HUGEINT) AS s,
       count(*) FILTER(WHERE value>4090) AS high,bit_or(value::UBIGINT) AS m
FROM read_root_dataset('$WORK_DIR/index_cursor','/TestEvent/vecHit/weights/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so',reader_mode := 'object')
GROUP BY event_fk;
CREATE TEMP TABLE expected_groups AS SELECT * FROM group_query;
CREATE TEMP TABLE expected_join_groups AS SELECT * FROM group_join_query;
CREATE TEMP TABLE expected_cursor AS SELECT * FROM group_cursor;
CREATE TEMP TABLE expected_mixed AS SELECT * FROM group_mixed_payload;
SET root_structural_aggregate='on';
CREATE TEMP TABLE actual_groups AS SELECT * FROM group_query;
CREATE TEMP TABLE actual_join_groups AS SELECT * FROM group_join_query;
CREATE TEMP TABLE actual_cursor AS SELECT * FROM group_cursor;
CREATE TEMP TABLE actual_mixed AS SELECT * FROM group_mixed_payload;
SELECT NOT EXISTS(SELECT * FROM expected_mixed EXCEPT ALL SELECT * FROM actual_mixed)
   AND NOT EXISTS(SELECT * FROM actual_mixed EXCEPT ALL SELECT * FROM expected_mixed);
SELECT NOT EXISTS(SELECT * FROM expected_groups EXCEPT ALL SELECT * FROM actual_groups)
   AND NOT EXISTS(SELECT * FROM actual_groups EXCEPT ALL SELECT * FROM expected_groups);
SELECT NOT EXISTS(SELECT * FROM expected_join_groups EXCEPT ALL SELECT * FROM actual_join_groups)
   AND NOT EXISTS(SELECT * FROM actual_join_groups EXCEPT ALL SELECT * FROM expected_join_groups);
SELECT max(n)=4099 AND sum(n)=4399
   AND NOT EXISTS(SELECT * FROM expected_cursor EXCEPT ALL SELECT * FROM actual_cursor)
   AND NOT EXISTS(SELECT * FROM actual_cursor EXCEPT ALL SELECT * FROM expected_cursor)
FROM actual_cursor;
SET threads=1;
SELECT NOT EXISTS(SELECT * FROM expected_join_groups EXCEPT ALL SELECT * FROM group_join_query)
   AND NOT EXISTS(SELECT * FROM group_join_query EXCEPT ALL SELECT * FROM expected_join_groups);
SELECT count(*)=0 FROM (SELECT event_fk,count(*) FROM group_hits WHERE vecHit_idx<0 GROUP BY event_fk);
EXPLAIN SELECT * FROM group_query;
EXPLAIN SELECT * FROM group_join_query;
EXPLAIN SELECT * FROM group_cursor;
EXPLAIN SELECT * FROM group_mixed_payload;
SQL
AGGREGATE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: < "$WORK_DIR/structural-aggregate.sql")"
if [[ "$(grep -c '^true$' <<< "$AGGREGATE_RESULT")" != 6 ]] ||
   [[ "$(grep -Eic 'ROOT_STRUCTURAL_AGGREGATE|Root Structural Aggregate' <<< "$AGGREGATE_RESULT")" -lt 4 ]]; then
    echo "ROOT structural GROUP BY parity or optimizer regression: $AGGREGATE_RESULT" >&2
    exit 1
fi
AGGREGATE_DISABLED="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: <<SQL
SET root_structural_aggregate='off';
EXPLAIN SELECT event_fk,count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so') GROUP BY event_fk;
SET root_structural_aggregate='auto';
EXPLAIN SELECT event_fk,count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so') GROUP BY event_fk;
SET root_structural_aggregate='on';
EXPLAIN SELECT event_fk%2,count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so') GROUP BY event_fk%2;
EXPLAIN SELECT event_fk,count(DISTINCT value) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so') GROUP BY event_fk;
SQL
)"
if grep -Eiq 'ROOT_STRUCTURAL_AGGREGATE|Root Structural Aggregate' <<< "$AGGREGATE_DISABLED"; then
    echo "ROOT structural GROUP BY selected for disabled or unsupported plan" >&2
    exit 1
fi
echo "[OK] structural GROUP BY preserves native aggregate semantics and chunk boundaries" >&2
python3 -u "$PROJECT_DIR/test/production/test_structural_aggregate_keys.py" "$WORK_DIR" "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}"

# All numeric consumers must preserve integers above the double precision limit.
SHARED_NUMERIC_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) = 1 FROM root_build_index(
    '$WORK_DIR/data/ancestor.root', 'Events',
    '/TestEvent/vecHit/exact_id,/TestEvent/vecHit/exact_uid',
    '$WORK_DIR/index_shared_numeric',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    catalog_mode := 'sqlite', index_threads := 1, bloom_bytes := 64, allow_partial := false
) WHERE status = 'OK';
CREATE TEMP TABLE numeric_oracle AS
SELECT entry_id, vecHit_idx, exact_id, exact_uid FROM read_root(
    '$WORK_DIR/data/ancestor.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit', reader_mode := 'object');
CREATE TEMP VIEW numeric_signed AS
SELECT event_fk, entry_id, vecHit_idx, value FROM read_root_dataset(
    '$WORK_DIR/index_shared_numeric', '/TestEvent/vecHit/exact_id',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized');
CREATE TEMP VIEW numeric_unsigned AS
SELECT event_fk, entry_id, vecHit_idx, value FROM read_root_dataset(
    '$WORK_DIR/index_shared_numeric', '/TestEvent/vecHit/exact_uid',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized');
CREATE TEMP TABLE numeric_actual AS
SELECT a.entry_id, a.vecHit_idx, a.value AS exact_id, b.value AS exact_uid
FROM numeric_signed a JOIN numeric_unsigned b USING(event_fk, vecHit_idx);
SELECT (SELECT count(*) FROM numeric_actual) = 3
   AND NOT EXISTS (SELECT * FROM numeric_oracle EXCEPT ALL SELECT * FROM numeric_actual)
   AND NOT EXISTS (SELECT * FROM numeric_actual EXCEPT ALL SELECT * FROM numeric_oracle)
   AND NOT EXISTS (
       SELECT entry_id, vecHit_idx, exact_id FROM numeric_oracle
       EXCEPT ALL SELECT entry_id, vecHit_idx, value FROM numeric_signed)
   AND NOT EXISTS (
       SELECT entry_id, vecHit_idx, value FROM numeric_signed
       EXCEPT ALL SELECT entry_id, vecHit_idx, exact_id FROM numeric_oracle)
   AND NOT EXISTS (
       SELECT entry_id, vecHit_idx, exact_uid FROM numeric_oracle
       EXCEPT ALL SELECT entry_id, vecHit_idx, value FROM numeric_unsigned)
   AND NOT EXISTS (
       SELECT entry_id, vecHit_idx, value FROM numeric_unsigned
       EXCEPT ALL SELECT entry_id, vecHit_idx, exact_uid FROM numeric_oracle);
EXPLAIN ANALYZE SELECT sum(a.value), sum(b.value)
FROM numeric_signed a JOIN numeric_unsigned b USING(event_fk, vecHit_idx);
SQL
)"
if [[ "$(head -n 2 <<<"$SHARED_NUMERIC_RESULT")" != $'true\ntrue' ]] ||
   ! grep -q 'ROOT_STRUCTURAL_JOIN' <<<"$SHARED_NUMERIC_RESULT"; then
    echo "shared numeric output lost exact integer tuples: $SHARED_NUMERIC_RESULT" >&2
    exit 1
fi
echo "[OK] direct, indexed and structural join numeric output preserves exact signed/unsigned tuples" >&2




JOIN_MATRIX_SQL="$WORK_DIR/join-combinations.sql"
{
    cat <<SQL
LOAD parquet;
SET threads=1;
CREATE TEMP TABLE join_native(event_fk UBIGINT, vecHit_idx INTEGER, weight INTEGER);
INSERT INTO join_native VALUES (3,0,2),(3,1,3),(3,-1,90),(4,0,90);
SQL
    for reader in serialized auto object; do
        cat <<SQL
CREATE TEMP VIEW join_u_${reader} AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := '${reader}')
WHERE event_fk = 3;
CREATE TEMP VIEW join_compressed_${reader} AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/compressed',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := '${reader}')
WHERE event_fk = 3;
SQL
    done
    cat <<SQL
SELECT 'fixture_keys', count(*) = 2 AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1 AND sum(value) = 29
FROM join_u_serialized;
SQL
    for reader in serialized auto object; do
        cat <<SQL
SELECT 'root_native_${reader}', count(*) = 2 AND sum(h.value) = 29 AND sum(n.weight) = 5
FROM join_u_${reader} h JOIN join_native n USING(event_fk, vecHit_idx);
SELECT 'native_root_${reader}', count(*) = 2 AND sum(h.value) = 29 AND sum(n.weight) = 5
FROM join_native n JOIN join_u_${reader} h USING(event_fk, vecHit_idx);
SQL
        for other in serialized auto object; do
            cat <<SQL
SELECT 'root_root_${reader}_${other}', count(*) = 2 AND sum(h.value) = 29 AND abs(sum(w.value) - 29) < 0.01
FROM join_u_${reader} h JOIN join_compressed_${other} w USING(event_fk, vecHit_idx);
SELECT 'root_root_native_${reader}_${other}',
       count(*) = 2 AND sum(h.value) = 29 AND abs(sum(w.value) - 29) < 0.01 AND sum(n.weight) = 5
FROM join_u_${reader} h JOIN join_compressed_${other} w USING(event_fk, vecHit_idx)
JOIN join_native n USING(event_fk, vecHit_idx);
SQL
        done
    done
    cat <<SQL
SELECT 'native_root_root', count(*) = 2 AND sum(h.value) = 29 AND abs(sum(w.value) - 29) < 0.01 AND sum(n.weight) = 5
FROM join_native n JOIN join_u_object h USING(event_fk, vecHit_idx)
JOIN join_compressed_serialized w USING(event_fk, vecHit_idx);
SELECT 'root_native_root', count(*) = 2 AND sum(h.value) = 29 AND abs(sum(w.value) - 29) < 0.01 AND sum(n.weight) = 5
FROM join_u_auto h JOIN join_native n USING(event_fk, vecHit_idx)
JOIN join_compressed_object w USING(event_fk, vecHit_idx);
SELECT 'root_root_native_reverse', count(*) = 2 AND sum(h.value) = 29 AND abs(sum(w.value) - 29) < 0.01 AND sum(n.weight) = 5
FROM join_compressed_auto w JOIN join_u_serialized h USING(event_fk, vecHit_idx)
JOIN join_native n USING(event_fk, vecHit_idx);
SELECT 'root_root_on', count(*) = 2 AND sum(h.value) = 29 AND abs(sum(w.value) - 29) < 0.01
FROM join_u_object h JOIN join_compressed_auto w
ON h.event_fk = w.event_fk AND h.vecHit_idx = w.vecHit_idx;
SELECT 'root_root_single_key', count(*) = 4 AND
       count(*) FILTER (WHERE h.vecHit_idx = w.vecHit_idx) = 2 AND
       sum(h.value) FILTER (WHERE h.vecHit_idx = w.vecHit_idx) = 29
FROM join_u_serialized h JOIN join_compressed_object w ON h.event_fk = w.event_fk;
SELECT 'root_right_native', count(*) = 4 AND count(h.value) = 2 AND sum(n.weight) = 185
FROM join_u_auto h RIGHT JOIN join_native n USING(event_fk, vecHit_idx);
SELECT 'root_full_native', count(*) = 4 AND count(h.value) = 2 AND sum(n.weight) = 185
FROM join_u_auto h FULL JOIN join_native n USING(event_fk, vecHit_idx);
SELECT 'native_left_root', count(*) = 4 AND count(h.value) = 2 AND sum(h.value) = 29
FROM join_native n LEFT JOIN join_u_object h USING(event_fk, vecHit_idx);
SELECT 'native_semi_root', count(*) = 2 AND sum(n.weight) = 5
FROM join_native n SEMI JOIN join_u_auto h USING(event_fk, vecHit_idx);
SELECT 'native_anti_root', count(*) = 2 AND sum(n.weight) = 180
FROM join_native n ANTI JOIN join_u_serialized h USING(event_fk, vecHit_idx);
SQL
} > "$JOIN_MATRIX_SQL"
JOIN_MATRIX_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$JOIN_MATRIX_SQL")"
JOIN_MATRIX_PASSED="$(printf '%s\n' "$JOIN_MATRIX_RESULT" | grep -Ec '^[a-z0-9_]+,true$' || true)"
if [[ "$JOIN_MATRIX_PASSED" -ne 35 || "$(printf '%s\n' "$JOIN_MATRIX_RESULT" | wc -l)" -ne 35 ]]; then
    echo "ROOT/native and mixed-reader JOIN matrix failed ($JOIN_MATRIX_PASSED/35): $JOIN_MATRIX_RESULT" >&2
    exit 1
fi
echo "[OK] 35 ROOT/native JOIN combinations across serialized, auto and object readers" >&2

for reader in serialized auto object; do
    for workers in 1 4; do
        BRIDGE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SET threads=$workers;
CREATE TEMP VIEW bridge_root AS SELECT event_fk,source_id,vecHit_idx,value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := '$reader')
WHERE event_fk=3;
CREATE TEMP TABLE bridge_runs AS SELECT DISTINCT source_id,295300::BIGINT AS run FROM bridge_root;
CREATE TEMP TABLE bridge_targets(event_id BIGINT);
INSERT INTO bridge_targets VALUES (295300::BIGINT*4294967296+9),(295301::BIGINT*4294967296+9);
CREATE TEMP TABLE bridge_actual AS
SELECT h.event_fk,s.run*4294967296+CAST(h.value AS BIGINT) AS event_id
FROM bridge_root h JOIN bridge_runs s USING(source_id)
SEMI JOIN bridge_targets t ON t.event_id=s.run*4294967296+CAST(h.value AS BIGINT)
WHERE h.vecHit_idx=0;
SELECT count(*)=1 AND min(event_fk)=3 AND min(event_id)=295300::BIGINT*4294967296+9 FROM bridge_actual;
WITH header_keys AS (
    SELECT h.event_fk,s.run*4294967296+CAST(h.value AS BIGINT) AS event_id
    FROM bridge_root h JOIN bridge_runs s USING(source_id) WHERE h.vecHit_idx=0
)
SELECT count(*)=1 AND min(event_fk)=3 AND min(event_id)=295300::BIGINT*4294967296+9
FROM header_keys SEMI JOIN bridge_targets USING(event_id);
WITH headers AS MATERIALIZED (SELECT * FROM bridge_root WHERE vecHit_idx=0),
expected AS (SELECT h.event_fk,s.run*4294967296+CAST(h.value AS BIGINT) AS event_id
             FROM headers h JOIN bridge_runs s USING(source_id)
             SEMI JOIN bridge_targets t ON t.event_id=s.run*4294967296+CAST(h.value AS BIGINT))
SELECT (SELECT count(*) FROM expected)=1
AND NOT EXISTS(SELECT * FROM expected EXCEPT ALL SELECT * FROM bridge_actual)
AND NOT EXISTS(SELECT * FROM bridge_actual EXCEPT ALL SELECT * FROM expected);
SELECT count(*)=1 AND min(h.event_fk)=3 AND min(h.value)=20
FROM bridge_root h JOIN bridge_runs s USING(source_id)
ANTI JOIN bridge_targets t ON t.event_id=s.run*4294967296+CAST(h.value AS BIGINT);
SQL
)"
        if [[ "$BRIDGE_RESULT" != $'true\ntrue\ntrue\ntrue' ]]; then
            echo "ROOT/native computed SEMI/ANTI regression failed ($reader/$workers): $BRIDGE_RESULT" >&2
            exit 1
        fi
    done
done
echo "[OK] 24 computed ROOT/native SEMI/ANTI JOIN controls" >&2

cat > "$WORK_DIR/fixed-array.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/a.root',
    'Events',
    '/TestEvent/vertex',
    '$WORK_DIR/index_vertex',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
)
WHERE status = 'OK';
CREATE TEMP MACRO current_root_snapshot() AS (
    SELECT arg_max(root_snapshot_id, committed_at_ns)
    FROM read_parquet('$WORK_DIR/index_vertex/warehouse/root_index/commits/data/*.parquet')
);
SELECT count(*) = 9
       AND count(DISTINCT event_fk) = 3
       AND min(vertex_idx) = 0
       AND max(vertex_idx) = 2
       AND sum(value) = 99
FROM read_root_dataset(
    '$WORK_DIR/index_vertex',
    '/TestEvent/vertex',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT index_signature = 'vertex_idx'
       AND root_type = 'float'
FROM read_parquet('$WORK_DIR/index_vertex/warehouse/root_index/schemas/data/*.parquet', filename = true)
WHERE logical_path = '/TestEvent/vertex'
  AND filename LIKE '%' || current_root_snapshot() || '-%';
SELECT count(*) = 1
       AND bool_and(is_fixed_array)
       AND min(array_length) = 3
       AND min(array_dimensions) = '3'
FROM read_parquet('$WORK_DIR/index_vertex/warehouse/root_index/access/data/*.parquet', filename = true)
WHERE field_name = 'vertex'
  AND filename LIKE '%' || current_root_snapshot() || '-%';
SQL

FIXED_ARRAY_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/fixed-array.sql")"
if [[ "$FIXED_ARRAY_RESULT" != $'1\ntrue\ntrue\ntrue' ]]; then
    echo "unexpected fixed-array result: $FIXED_ARRAY_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/multidim-array.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/a.root',
    'Events',
    '/TestEvent/matrix',
    '$WORK_DIR/index_matrix',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
)
WHERE status = 'OK';
CREATE TEMP MACRO current_root_snapshot() AS (
    SELECT arg_max(root_snapshot_id, committed_at_ns)
    FROM read_parquet('$WORK_DIR/index_matrix/warehouse/root_index/commits/data/*.parquet')
);
SELECT count(*) = 18
       AND count(DISTINCT event_fk) = 3
       AND min(matrix_dim0_idx) = 0 AND max(matrix_dim0_idx) = 1
       AND min(matrix_dim1_idx) = 0 AND max(matrix_dim1_idx) = 2
       AND sum(value) = 225
FROM read_root_dataset(
    '$WORK_DIR/index_matrix',
    '/TestEvent/matrix',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT index_signature = 'matrix_dim0_idx,matrix_dim1_idx'
FROM read_parquet('$WORK_DIR/index_matrix/warehouse/root_index/schemas/data/*.parquet', filename = true)
WHERE logical_path = '/TestEvent/matrix'
  AND filename LIKE '%' || current_root_snapshot() || '-%';
SELECT count(*) = 1
       AND bool_and(is_fixed_array)
       AND min(array_rank) = 2
       AND min(array_length) = 6
       AND min(array_dimensions) = '2x3'
FROM read_parquet('$WORK_DIR/index_matrix/warehouse/root_index/access/data/*.parquet', filename = true)
WHERE field_name = 'matrix'
  AND filename LIKE '%' || current_root_snapshot() || '-%';
SQL

MULTIDIM_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/multidim-array.sql")"
if [[ "$MULTIDIM_RESULT" != $'1\ntrue\ntrue\ntrue' ]]; then
    echo "unexpected multidimensional-array result: $MULTIDIM_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/inherited.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/a.root',
    'Events',
    '/TestEvent/inherited',
    '$WORK_DIR/index_inherited',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    index_threads := 1,
    allow_partial := false
)
WHERE status = 'OK';
SELECT count(*) = 3 AND min(value) = 9000 AND max(value) = 9002
FROM read_root_dataset(
    '$WORK_DIR/index_inherited',
    '/TestEvent/inherited',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SQL

INHERITED_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/inherited.sql")"
if [[ "$INHERITED_RESULT" != $'1\ntrue' ]]; then
    echo "unexpected inherited-field result: $INHERITED_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/ancestor.sql" <<SQL
LOAD parquet;
CREATE TEMP TABLE ancestor_status AS
SELECT *
FROM root_build_index(
    '$WORK_DIR/data/ancestor.root',
    'Events',
    '/TestEvent/vecHit/u',
    '$WORK_DIR/index_ancestor',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    reader_mode := 'serialized',
    raw_validation_entries := 2,
    index_threads := 1000,
    bloom_bytes := 64,
    allow_partial := false
);
SELECT count(*) = 1
       AND min(effective_threads) = 1
       AND min(requested_threads) = 1000
       AND min(flattened_values) = 3
FROM ancestor_status
WHERE status = 'OK';
CREATE TEMP MACRO current_root_snapshot() AS (
    SELECT arg_max(root_snapshot_id, committed_at_ns)
    FROM read_parquet('$WORK_DIR/index_ancestor/warehouse/root_index/commits/data/*.parquet')
);
SELECT count(*) = 3 AND sum(value) = 6
FROM read_root_dataset(
    '$WORK_DIR/index_ancestor',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);
SELECT count(DISTINCT column_id) = 1
       AND bool_and(basket_branch_mode = 'ancestor')
       AND min(length(basket_branch_name)) > 0
FROM read_parquet('$WORK_DIR/index_ancestor/warehouse/root_index/baskets/data/*.parquet', filename = true)
WHERE filename LIKE '%' || current_root_snapshot() || '-%';

CREATE TEMP TABLE ancestor_nested_status AS
SELECT *
FROM root_build_index(
    '$WORK_DIR/data/ancestor.root',
    'Events',
    '/TestEvent/vecHit/refs/value',
    '$WORK_DIR/index_ancestor_nested',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    reader_mode := 'serialized',
    raw_validation_entries := 2,
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
);
SELECT count(*) = 1 AND min(flattened_values) = 5
FROM ancestor_nested_status
WHERE status = 'OK';
SELECT count(*) = 5
       AND sum(value) = 30
       AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 1
       AND min(refs_idx) = 0 AND max(refs_idx) = 1
FROM read_root_dataset(
    '$WORK_DIR/index_ancestor_nested',
    '/TestEvent/vecHit/refs/value',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized',
    raw_validation_entries := 2
);

-- Fixed array read from the full TestEvent object; ancestor branch is basket metadata only.
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/ancestor.root',
    'Events',
    '/TestEvent/vecHit/uv',
    '$WORK_DIR/index_ancestor_uv',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
)
WHERE status = 'OK';
SELECT count(*) = 6
       AND min(uv_idx) = 0 AND max(uv_idx) = 1
       AND abs(sum(value) - 13.5) < 0.00001
FROM read_root_dataset(
    '$WORK_DIR/index_ancestor_uv',
    '/TestEvent/vecHit/uv',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SQL

ANCESTOR_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/ancestor.sql")"
if [[ "$ANCESTOR_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue\n1\ntrue' ]]; then
    echo "unexpected ancestor-fallback result: $ANCESTOR_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/dataset-multiaxis.sql" <<SQL
LOAD parquet;
SELECT count(*) = 1
FROM root_build_index(
    '$WORK_DIR/data/ancestor.root', 'Events', '/TestEvent/vecHit/params/Cov',
    '$WORK_DIR/index_nested_axes', dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_validation_entries := 0,
    catalog_mode := 'sqlite', index_threads := 1, bloom_bytes := 64, allow_partial := false
) WHERE status = 'OK';
CREATE TEMP TABLE axis_oracle AS
SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
FROM read_root('$WORK_DIR/data/ancestor.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit/params/Cov', reader_mode := 'object');
SQL
for condition in '(vecHit_idx = 1 OR Cov_idx = 2)' \
                 '(vecHit_idx = 0 AND Cov_idx = 2)' \
                 '(vecHit_idx = 1 OR (params_idx = 0 AND Cov_idx < 2))' \
                 'NOT (vecHit_idx = 0 OR Cov_idx = 0)'; do
    cat >> "$WORK_DIR/dataset-multiaxis.sql" <<SQL
SELECT NOT EXISTS (
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, value AS Cov
    FROM read_root_dataset('$WORK_DIR/index_nested_axes', '/TestEvent/vecHit/params/Cov',
        dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
        raw_validation_entries := 0)
    WHERE $condition
    EXCEPT ALL
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov FROM axis_oracle WHERE $condition
) AND NOT EXISTS (
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov FROM axis_oracle WHERE $condition
    EXCEPT ALL
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, value AS Cov
    FROM read_root_dataset('$WORK_DIR/index_nested_axes', '/TestEvent/vecHit/params/Cov',
        dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
        raw_validation_entries := 0)
    WHERE $condition
);
SQL
done
cat >> "$WORK_DIR/dataset-multiaxis.sql" <<SQL
EXPLAIN ANALYZE SELECT count(*)
FROM read_root_dataset('$WORK_DIR/index_nested_axes', '/TestEvent/vecHit/params/Cov',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_validation_entries := 0)
WHERE vecHit_idx = 1 OR Cov_idx = 2;
SQL
MULTI_AXIS_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/dataset-multiaxis.sql")"
if [[ "$(grep -c '^true$' <<< "$MULTI_AXIS_RESULT")" != "5" ]] ||
   ! grep -q 'Structural Index Pushdown' <<< "$MULTI_AXIS_RESULT"; then
    echo "multidimensional DuckDB structural pushdown regression failed: $MULTI_AXIS_RESULT" >&2
    exit 1
fi


# Explicit serialized mode must not be rejected merely because two indexed
# columns share the same physical ROOT ancestor branch.
cat > "$WORK_DIR/serialized-siblings.sql" <<SQL
LOAD parquet;
SELECT count(*) = 1
       AND min(flattened_values) = 9
       AND bool_and(contains(message, 'serialized=2, object_fallback=0'))
       AND bool_and(CAST(split_part(message, 'shared_basket_loads=', 2) AS UBIGINT) > 0)
       AND bool_and(CAST(split_part(message, 'shared_basket_loads=', 2) AS UBIGINT) <= baskets / 2)
FROM root_build_index(
    '$WORK_DIR/data/ancestor.root',
    'Events',
    '/TestEvent/vecHit/u,/TestEvent/vecHit/uv',
    '$WORK_DIR/index_serialized_siblings',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized',
    raw_validation_entries := 2,
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
)
WHERE status = 'OK';
SQL
SERIALIZED_SIBLINGS_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/serialized-siblings.sql")"
if [[ "$SERIALIZED_SIBLINGS_RESULT" != "true" ]]; then
    echo "explicit serialized sibling paths unexpectedly fell back: $SERIALIZED_SIBLINGS_RESULT" >&2
    exit 1
fi

# AUTO and SERIALIZED must share ROOT basket access where supported.
cat > "$WORK_DIR/auto-serialized-siblings.sql" <<SQL
LOAD parquet;
SELECT count(*) = 1 AND min(flattened_values) = 9
       AND bool_and(contains(message, 'serialized=2, object_fallback=0'))
       AND bool_and(CAST(split_part(message, 'shared_basket_loads=', 2) AS UBIGINT) > 0)
FROM root_build_index(
    '$WORK_DIR/data/ancestor.root', 'Events',
    '/TestEvent/vecHit/u,/TestEvent/vecHit/uv',
    '$WORK_DIR/index_auto_serialized_siblings',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'auto', raw_validation_entries := 2,
    index_threads := 1, bloom_bytes := 64, allow_partial := false
)
WHERE status = 'OK';
SQL
AUTO_SIBLINGS_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/auto-serialized-siblings.sql")"
if [[ "$AUTO_SIBLINGS_RESULT" != "true" ]]; then
    echo "automatic multi-path indexing unexpectedly fell back: $AUTO_SIBLINGS_RESULT" >&2
    exit 1
fi

# One semantic relation may project multiple sibling columns irrespective of
# the physical ROOT branch layout. The object oracle and strict serialized
# route must return identical full row tuples, not just equal row counts.
cat > "$WORK_DIR/semantic-relation-columns.sql" <<SQL
WITH
object_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, kind, exact_id
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'object'
    )
),
serialized_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, kind, exact_id
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized',
        raw_validation_entries := 0
    )
)
SELECT (SELECT count(*) FROM object_rows) = 3
       AND NOT EXISTS (SELECT * FROM object_rows EXCEPT ALL SELECT * FROM serialized_rows)
       AND NOT EXISTS (SELECT * FROM serialized_rows EXCEPT ALL SELECT * FROM object_rows);
SQL
SEMANTIC_RELATION_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/semantic-relation-columns.sql")"
if [[ "$SEMANTIC_RELATION_RESULT" != "true" ]]; then
    echo "semantic relation columns diverged between object and serialized ROOT: $SEMANTIC_RELATION_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/mixed-layout.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM root_build_index(
    '$WORK_DIR/data/*.root',
    'Events',
    '/TestEvent/vecHit/u',
    '$WORK_DIR/index_mixed_layout',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    catalog_mode := 'sqlite',
    index_threads := 8,
    bloom_bytes := 64,
    allow_partial := false
)
WHERE status = 'OK';
CREATE TEMP MACRO current_root_snapshot() AS (
    SELECT arg_max(root_snapshot_id, committed_at_ns)
    FROM read_parquet('$WORK_DIR/index_mixed_layout/warehouse/root_index/commits/data/*.parquet')
);
SELECT count(*) = 17 AND count(DISTINCT event_fk) = 9
FROM read_root_dataset(
    '$WORK_DIR/index_mixed_layout',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT (SELECT count(DISTINCT schema_id)
        FROM read_parquet('$WORK_DIR/index_mixed_layout/warehouse/root_index/schemas/data/*.parquet', filename = true)
        WHERE filename LIKE '%' || current_root_snapshot() || '-%') = 1
       AND (SELECT count(DISTINCT basket_branch_mode)
        FROM read_parquet('$WORK_DIR/index_mixed_layout/warehouse/root_index/baskets/data/*.parquet', filename = true)
        WHERE filename LIKE '%' || current_root_snapshot() || '-%') >= 2;
SQL

MIXED_LAYOUT_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/mixed-layout.sql")"
if [[ "$MIXED_LAYOUT_RESULT" != $'5\ntrue\ntrue' ]]; then
    echo "unexpected mixed-layout result: $MIXED_LAYOUT_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/lineage-stats.sql" <<SQL
LOAD parquet;
SELECT count(*) = 11
       AND count(source_id) = 11
       AND count(entry_id) = 11
       AND count(DISTINCT source_id) = 3
       AND min(entry_id) = 0
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT row_count = 11
       AND non_null_count = 11
       AND null_count = 0
       AND basket_count > 0
       AND compressed_bytes > 0
FROM root_dataset_stats('$WORK_DIR/index', '/TestEvent/vecHit/u');
SQL
LINEAGE_STATS_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/lineage-stats.sql")"
if [[ "$LINEAGE_STATS_RESULT" != $'true\ntrue' ]]; then
    echo "unexpected lineage/stats result: $LINEAGE_STATS_RESULT" >&2
    exit 1
fi

SOURCE_ID_A="$(python3 - "$WORK_DIR/fixture-manifest.json" "$WORK_DIR/data/a.root" <<'PY2'
import json,sys
manifest=json.load(open(sys.argv[1]))
print(next(row["source_id"] for row in manifest["files"] if row["uri"] == sys.argv[2]))
PY2
)"
if [[ -z "$SOURCE_ID_A" ]]; then
    echo "cannot resolve fixture source_id for a.root" >&2
    exit 1
fi
cat > "$WORK_DIR/entry-selection.sql" <<SQL
LOAD parquet;
SELECT count(*) = 5
       AND count(DISTINCT source_id) = 1
       AND min(source_id) = '$SOURCE_ID_A'
       AND count(DISTINCT entry_id) = 2
       AND min(entry_id) = 0
       AND max(entry_id) = 2
       AND abs(sum(value) - 53.0) < 0.00001
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries":[2]}}'
);
SELECT count(*) = 5 AND count(DISTINCT entry_id) = 2 AND abs(sum(value) - 53.0) < 0.00001
FROM read_root_dataset(
    '$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[999999,1000000],[2,3],[0,1],[1,1]]}}'
);
EXPLAIN ANALYZE
SELECT *
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries":[2]}}'
);
SQL
ENTRY_SELECTION_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/entry-selection.sql")"
ENTRY_SELECTION_METRIC="$(profile_metric 'Explicit Entry Selections' <<<"$ENTRY_SELECTION_RESULT" || true)"
PROCESSED_ENTRIES="$(profile_metric 'Processed Entries' <<<"$ENTRY_SELECTION_RESULT" || true)"
if [[ "$(printf '%s\n' "$ENTRY_SELECTION_RESULT" | head -n 2)" != $'true\ntrue' ]] || \
   [[ "$ENTRY_SELECTION_METRIC" != "1" ]] || \
   [[ -z "$PROCESSED_ENTRIES" || "$PROCESSED_ENTRIES" -lt 1 ]]; then
    echo "unexpected exact entry-selection result: $ENTRY_SELECTION_RESULT" >&2
    exit 1
fi

SPARSE_FILE_PARITY="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
CREATE TEMP TABLE all_hits AS
SELECT event_fk, source_id, entry_id, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so');
WITH expected AS (
    SELECT * FROM all_hits WHERE source_id = '$SOURCE_ID_A' AND entry_id IN (0,2)
), actual AS MATERIALIZED (
    SELECT event_fk, source_id, entry_id, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        entry_selection := '{"$SOURCE_ID_A":{"entries":[0,1,2]}}')
    WHERE CAST(entry_id AS HUGEINT) IN (0,2,200,400,600,800,1000,1200,1400,1600,1800,2000)
)
SELECT (SELECT count(*) FROM actual) = 5
    AND NOT EXISTS (SELECT * FROM expected EXCEPT ALL SELECT * FROM actual)
    AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM expected);
SQL
)"
if [[ "$SPARSE_FILE_PARITY" != true ]]; then
    echo "SQL/explicit source-local entry selection mismatch: $SPARSE_FILE_PARITY" >&2
    exit 1
fi

ENTRY_SELECTION_VALUE_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
EXPLAIN ANALYZE
SELECT *
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries":[2]}}'
)
WHERE value IN (5,11,1000);
SQL
)"
ENTRY_SELECTION_BLOOM_BYTES="$(profile_metric 'Bloom Metadata Bytes' <<<"$ENTRY_SELECTION_VALUE_PROFILE" || true)"
ENTRY_SELECTION_VALUE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
SELECT count(*) = 2
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries":[2]}}'
)
WHERE value IN (5,11,1000);
SQL
)"
if [[ "$ENTRY_SELECTION_BLOOM_BYTES" != "0" || "$ENTRY_SELECTION_VALUE_RESULT" != "true" ]]; then
    echo "explicit entry selection loaded full-catalog Bloom metadata or changed results" >&2
    printf '%s\n' "$ENTRY_SELECTION_VALUE_PROFILE" >&2
    exit 1
fi
echo "[OK] explicit entry selection skips full-catalog Bloom materialization" >&2

cat > "$WORK_DIR/predicate-selection.sql" <<SQL
CREATE TEMP TABLE predicate_reference AS
SELECT source_id, entry_id, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so');
CREATE TEMP TABLE predicate_selected AS
SELECT source_id, entry_id, vecHit_idx, value
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries":[2]}}',
    path_predicates := '[{"path":"/TestEvent/vecHit/u","op":"=","value":11,"quantifier":"matching"}]');
WITH expected AS (
    SELECT * FROM predicate_reference WHERE source_id='$SOURCE_ID_A' AND entry_id IN (0,2) AND value=11
)
SELECT (SELECT count(*) FROM expected)>0
   AND NOT EXISTS (SELECT * FROM expected EXCEPT ALL SELECT * FROM predicate_selected)
   AND NOT EXISTS (SELECT * FROM predicate_selected EXCEPT ALL SELECT * FROM expected);
EXPLAIN ANALYZE SELECT count(value) FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection := '{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries":[2]}}',
    path_predicates := '[{"path":"/TestEvent/vecHit/u","op":"=","value":11,"quantifier":"matching"}]');
SQL
PREDICATE_SELECTED_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/predicate-selection.sql")"
PREDICATE_FULL_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
EXPLAIN ANALYZE SELECT count(value) FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_predicates := '[{"path":"/TestEvent/vecHit/u","op":"=","value":11,"quantifier":"matching"}]');
SQL
)"
SELECTED_PREDICATE_BASKETS="$(profile_metric 'Predicate Index Baskets' <<<"$PREDICATE_SELECTED_RESULT" || true)"
FULL_PREDICATE_BASKETS="$(profile_metric 'Predicate Index Baskets' <<<"$PREDICATE_FULL_PROFILE" || true)"
SELECTED_PREDICATE_BLOOM="$(profile_metric 'Bloom Metadata Bytes' <<<"$PREDICATE_SELECTED_RESULT" || true)"
if [[ "$(head -n 1 <<<"$PREDICATE_SELECTED_RESULT")" != true || "$SELECTED_PREDICATE_BLOOM" != 0 || \
      -z "$SELECTED_PREDICATE_BASKETS" || -z "$FULL_PREDICATE_BASKETS" || \
      "$SELECTED_PREDICATE_BASKETS" -ge "$FULL_PREDICATE_BASKETS" || "$SELECTED_PREDICATE_BASKETS" -eq 0 ]]; then
    echo "predicate planning did not restrict metadata to selected sources or changed results" >&2
    exit 1
fi
echo "[OK] explicit entry selection restricts predicate metadata before planning" >&2


# The ROOT TTree cache is configured per file, never reset to a basket task range.
# Compare complete indexed tuples with the cache enabled and disabled.
cat > "$WORK_DIR/tree-cache-parity.sql" <<SQL
LOAD parquet;
SELECT source_id, entry_id, vecHit_idx, value
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'auto',
    tree_cache_bytes := 67108864
)
WHERE entry_id IN (0, 2)
ORDER BY source_id, entry_id, vecHit_idx, value;
SQL
sed 's/tree_cache_bytes := 67108864/tree_cache_bytes := 0/' \
    "$WORK_DIR/tree-cache-parity.sql" > "$WORK_DIR/tree-no-cache-parity.sql"

MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/tree-cache-parity.sql" > "$WORK_DIR/tree-cache-parity.csv" \
    2> "$WORK_DIR/tree-cache-parity.err"
MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/tree-no-cache-parity.sql" > "$WORK_DIR/tree-no-cache-parity.csv" \
    2> "$WORK_DIR/tree-no-cache-parity.err"
if grep -q 'TTreeCache::FillBuffer.*Inconsistency' "$WORK_DIR/tree-cache-parity.err"; then
    echo "ROOT TTreeCache cluster state inconsistent in indexed task scan" >&2
    cat "$WORK_DIR/tree-cache-parity.err" >&2
    exit 1
fi
if ! cmp -s "$WORK_DIR/tree-cache-parity.csv" "$WORK_DIR/tree-no-cache-parity.csv"; then
    echo "indexed tuple values differ with ROOT TTree cache enabled versus disabled" >&2
    diff -u "$WORK_DIR/tree-cache-parity.csv" "$WORK_DIR/tree-no-cache-parity.csv" >&2 || true
    exit 1
fi
echo "[OK] indexed ROOT tree-cache on/off complete tuple parity" >&2


# Adaptive cache must not let a sparse indexed query trigger a full-tree
# TTreeCache read-ahead. Dense scans retain the native ROOT cache, while
# explicit cache values override automatic admission in both directions.
cat > "$WORK_DIR/tree-cache-adaptive.sql" <<SQL
LOAD parquet;
EXPLAIN ANALYZE
SELECT sum(value)
FROM read_root_dataset(
    '$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
EXPLAIN ANALYZE
SELECT sum(value)
FROM read_root_dataset(
    '$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE entry_id < 1;
EXPLAIN ANALYZE
SELECT sum(value)
FROM read_root_dataset(
    '$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    tree_cache_bytes := 67108864
)
WHERE entry_id < 1;
EXPLAIN ANALYZE
SELECT sum(value)
FROM read_root_dataset(
    '$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    tree_cache_bytes := 0
);
SQL
CACHE_POLICY_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/tree-cache-adaptive.sql")"
if ! python3 -c '
import re
import sys

profile = sys.stdin.read()
enabled = [int(v) for v in re.findall(r"ROOT Cache Enabled Files:\s*(\d+)", profile)]
disabled = [int(v) for v in re.findall(r"ROOT Cache Disabled Files:\s*(\d+)", profile)]
if len(enabled) != 4 or len(disabled) != 4:
    raise SystemExit("missing adaptive ROOT cache metrics")
if not (enabled[0] > 0 and disabled[0] == 0):
    raise SystemExit("dense default scan did not retain the ROOT cache")
if not (enabled[1] == 0 and disabled[1] > 0):
    raise SystemExit("sparse default scan did not disable the ROOT cache")
if not (enabled[2] > 0 and disabled[2] == 0):
    raise SystemExit("explicit ROOT cache size was not honored")
if not (enabled[3] == 0 and disabled[3] > 0):
    raise SystemExit("explicit ROOT cache disable was not honored")
' <<< "$CACHE_POLICY_RESULT"; then
    echo "unexpected indexed ROOT cache admission: $CACHE_POLICY_RESULT" >&2
    exit 1
fi
echo "[OK] indexed ROOT adaptive cache admission and explicit overrides" >&2

cat > "$WORK_DIR/entry-selection-delta.json" <<JSON
{"$SOURCE_ID_A":{"ranges":[[0,1]],"entries_delta":{"base":2,"deltas":[]}}}
JSON
cat > "$WORK_DIR/limits-and-aggregates.sql" <<SQL
LOAD parquet;
.read $PROJECT_DIR/sql/root_dataset_aggregates.sql
SELECT count(*) = 3
       AND max(entry_id) <= 2
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    entry_selection_file := '$WORK_DIR/entry-selection-delta.json',
    row_limit := 3
);
SELECT row_count = 11 AND non_null_count = 11 AND min_value IS NOT NULL AND max_value IS NOT NULL
FROM root_dataset_stats('$WORK_DIR/index', '/TestEvent/vecHit/u');
SELECT row_count = 11 FROM root_dataset_count('$WORK_DIR/index', '/TestEvent/vecHit/u');
SELECT non_null_count = 11 FROM root_dataset_non_null_count('$WORK_DIR/index', '/TestEvent/vecHit/u');
SQL
LIMITS_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/limits-and-aggregates.sql")"
if [[ "$LIMITS_RESULT" != $'true\ntrue\ntrue\ntrue' ]]; then
    echo "unexpected row-limit/aggregate result: $LIMITS_RESULT" >&2
    exit 1
fi

# File-local entry_id and global event_fk must remain distinct in indexed ROOT scans.
cat > "$WORK_DIR/local-entry-pruning.sql" <<SQL
LOAD parquet;
WITH reference AS MATERIALIZED (
    SELECT source_id, entry_id, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u', dictionary := '$WORK_DIR/build/libTestEvent.so')
), filtered AS MATERIALIZED (
    SELECT source_id, entry_id, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u', dictionary := '$WORK_DIR/build/libTestEvent.so')
    WHERE entry_id = 0
), expected AS MATERIALIZED (SELECT * FROM reference WHERE entry_id = 0)
SELECT (SELECT count(*) FROM expected) > 0
       AND (SELECT count(DISTINCT source_id) FROM expected) > 1
       AND NOT EXISTS (SELECT * FROM expected EXCEPT ALL SELECT * FROM filtered)
       AND NOT EXISTS (SELECT * FROM filtered EXCEPT ALL SELECT * FROM expected);
WITH reference AS MATERIALIZED (
    SELECT source_id, event_fk, entry_id, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u', dictionary := '$WORK_DIR/build/libTestEvent.so')
), filtered AS MATERIALIZED (
    SELECT source_id, event_fk, entry_id, vecHit_idx, value
    FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u', dictionary := '$WORK_DIR/build/libTestEvent.so')
    WHERE entry_id = 0 AND event_fk >= 3 AND value > 0
), expected AS MATERIALIZED (SELECT * FROM reference WHERE entry_id = 0 AND event_fk >= 3 AND value > 0)
SELECT (SELECT count(*) FROM expected) > 0
       AND NOT EXISTS (SELECT * FROM expected EXCEPT ALL SELECT * FROM filtered)
       AND NOT EXISTS (SELECT * FROM filtered EXCEPT ALL SELECT * FROM expected);
SQL
LOCAL_ENTRY_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/local-entry-pruning.sql")"
if [[ "$LOCAL_ENTRY_RESULT" != $'true\ntrue' ]]; then
    echo "file-local entry_id pruning differs from its materialized oracle: $LOCAL_ENTRY_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/event-pruning.sql" <<SQL
LOAD parquet;
EXPLAIN ANALYZE
SELECT *
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE event_fk = 2;
SQL

EVENT_PRUNING_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/event-pruning.sql")"
if ! grep -q 'Skipped ROOT Entries' <<<"$EVENT_PRUNING_RESULT"; then
    echo "event-entry pruning metric is absent" >&2
    exit 1
fi

cat > "$WORK_DIR/null-pruning.sql" <<SQL
LOAD parquet;
SELECT count(*) = 0
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE value IS NULL;
EXPLAIN ANALYZE
SELECT count(*)
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE value IS NULL;
SQL
NULL_PRUNING_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/null-pruning.sql")"
if [[ "$(printf '%s\n' "$NULL_PRUNING_RESULT" | head -n 1)" != "true" ]]; then
    echo "unexpected IS NULL result: $NULL_PRUNING_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/in-bloom.sql" <<SQL
LOAD parquet;
EXPLAIN ANALYZE
SELECT count(*)
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
)
WHERE value IN (12345.0, 23456.0);
SQL
IN_BLOOM_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/in-bloom.sql")"
IN_SELECTED_FILES="$(profile_metric 'Selected ROOT Files' <<<"$IN_BLOOM_RESULT" || true)"
IN_DECODED_VALUES="$(profile_metric 'Decoded Values' <<<"$IN_BLOOM_RESULT" || true)"
if [[ "$IN_SELECTED_FILES" != "0" || "$IN_DECODED_VALUES" != "0" ]]; then
    echo "IN equality set should be rejected by basket Bloom filters" >&2
    echo "[IN_BLOOM] selected_files=${IN_SELECTED_FILES:-missing} decoded_values=${IN_DECODED_VALUES:-missing}" >&2
    printf '%s\n' "$IN_BLOOM_RESULT" >&2
    exit 1
fi

cat > "$WORK_DIR/metadata-count.sql" <<SQL
LOAD parquet;
CREATE TEMP TABLE count_reference AS
SELECT count(*) AS n FROM read_root('$WORK_DIR/data/[abc].root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',path_prefix := '/TestEvent/vecHit');
SELECT CASE WHEN (SELECT count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'))=(SELECT n FROM count_reference)
    AND (SELECT n FROM count_reference)=11 THEN true ELSE error('metadata count mismatch') END;
SELECT CASE WHEN (SELECT count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',row_limit:=0))=0
    AND (SELECT count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',row_limit:=3))=3
    THEN true ELSE error('metadata count row_limit mismatch') END;
SELECT CASE WHEN (SELECT count(value) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'))=11
    AND (SELECT count(*) FROM read_root_dataset('$WORK_DIR/index','/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so') WHERE value IN (12345.0,23456.0))=0
    THEN true ELSE error('metadata count filtered/value control mismatch') END;
EXPLAIN ANALYZE
SELECT count(*)
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SQL
METADATA_COUNT_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/metadata-count.sql")"
METADATA_ONLY_ROWS="$(profile_metric 'Metadata-only Rows' <<<"$METADATA_COUNT_RESULT" || true)"
METADATA_DECODED_VALUES="$(profile_metric 'Decoded Values' <<<"$METADATA_COUNT_RESULT" || true)"
METADATA_TASKS="$(profile_metric 'Coalesced Read Tasks' <<<"$METADATA_COUNT_RESULT" || true)"
METADATA_OPENED="$(profile_metric 'Opened ROOT Files' <<<"$METADATA_COUNT_RESULT" || true)"
if [[ "$METADATA_ONLY_ROWS" != "0" || "$METADATA_DECODED_VALUES" != "0" ||
      "$METADATA_TASKS" != "0" || "$METADATA_OPENED" != "0" ]] ||
   ! grep -Fq 'ROOT Metadata Count' <<< "$METADATA_COUNT_RESULT" ||
   [[ "$(grep -c '^true$' <<< "$METADATA_COUNT_RESULT")" != "3" ]]; then
    echo "COUNT(*) must return one exact aggregate without virtual rows or ROOT decoding: $METADATA_COUNT_RESULT" >&2
    exit 1
fi
echo '[OK] metadata COUNT(*) returns one row without virtual scan rows'


# Physical ancestor's fixed member must stream even with a small value limit.
cat > "$WORK_DIR/serialized-fixed-pager.sql" <<SQL
LOAD parquet;
CREATE TEMP TABLE pager_index_status AS
SELECT *
FROM root_build_index(
    '$WORK_DIR/serialized_page.root', 'Events', '/TestEvent/vecHit/u',
    '$WORK_DIR/serialized_pager_index',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_max_values_per_entry := 1, index_threads := 1,
    bloom_bytes := 64, allow_partial := false
);
SELECT count(*) = 1 FROM pager_index_status WHERE status = 'OK';
SELECT count(*) = 4099 AND min(value) = 0 AND max(value) = 4098
       AND abs(sum(value) - 8398851.0) < 0.00001
FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_max_values_per_entry := 1
);
EXPLAIN ANALYZE SELECT sum(value)
FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_max_values_per_entry := 1
);
SQL
PAGER_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/serialized-fixed-pager.sql")"
if [[ "$(printf '%s\n' "$PAGER_RESULT" | grep -c '^true$')" != "2" ]]; then
    echo "bounded serialized cursor regression failed: $PAGER_RESULT" >&2
    exit 1
fi
PAGER_PAGES="$(profile_metric 'Serialized Page Calls' <<<"$PAGER_RESULT" || true)"
PAGER_OBJECT="$(profile_metric 'GetEntry Calls' <<<"$PAGER_RESULT" || true)"
PAGER_VALUES="$(profile_metric 'Serialized Values' <<<"$PAGER_RESULT" || true)"
PAGER_DECODED="$(profile_metric 'Decoded Values' <<<"$PAGER_RESULT" || true)"
if [[ -z "$PAGER_PAGES" || "$PAGER_PAGES" -lt 3 || "$PAGER_OBJECT" != "0" ||
      "$PAGER_VALUES" != "4099" || "$PAGER_DECODED" != "4099" ]]; then
    echo "serialized pager did not emit bounded pages without ROOT object reads" >&2
    printf '%s\n' "$PAGER_RESULT" >&2
    exit 1
fi
echo "[OK] serialized fixed-member cursor bypassed entry-wide value staging" >&2

PROGRESS_RESULT="$(ROOT4DUCKDB_SCAN_PROGRESS=log "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: 2>&1 <<SQL
LOAD parquet;
SET threads=1;
SELECT sum(value)=8398851 FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_max_values_per_entry := 1);
SQL
)"
if ! grep -q '^true$' <<<"$PROGRESS_RESULT" ||
   ! grep -Eq '\[SCAN_PROGRESS\].*progress=100\.00% processed=1 skipped=0 planned=1 tasks=1/1' <<<"$PROGRESS_RESULT"; then
    echo "ROOT scan progress did not report exact completed entry and task counts: $PROGRESS_RESULT" >&2
    exit 1
fi
echo "[OK] ROOT scan progress reports completed entries independently of query progress" >&2

cat > "$WORK_DIR/scan-progress.sql" <<SQL
LOAD parquet;
PRAGMA disable_progress_bar;
SET threads=1;
SELECT sum(value)=8398851 FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_max_values_per_entry := 1);
SQL
REDIRECTED_PROGRESS="$(ROOT4DUCKDB_SCAN_PROGRESS=1 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: 2>&1 < "$WORK_DIR/scan-progress.sql")"
if ! grep -q '^true$' <<<"$REDIRECTED_PROGRESS" ||
   ! grep -Eq '\[SCAN_PROGRESS\].*progress=100\.00% processed=1 skipped=0 planned=1 tasks=1/1' <<<"$REDIRECTED_PROGRESS" ||
   [[ "$REDIRECTED_PROGRESS" == *$'\r'* ]]; then
    echo "redirected ROOT progress must use log format: $REDIRECTED_PROGRESS" >&2
    exit 1
fi
BAR_RESULT="$(ROOT4DUCKDB_SCAN_PROGRESS=1 python3 -c '
import errno, os, subprocess, sys, termios
master, slave = os.openpty()
attrs = termios.tcgetattr(slave)
attrs[1] &= ~termios.OPOST
termios.tcsetattr(slave, termios.TCSANOW, attrs)
with open(sys.argv[1], "rb") as sql:
    proc = subprocess.Popen(sys.argv[2:], stdin=sql, stdout=slave, stderr=slave)
os.close(slave)
try:
    while True:
        try:
            data = os.read(master, 65536)
        except OSError as exc:
            if exc.errno != errno.EIO:
                raise
            break
        if not data:
            break
        sys.stdout.buffer.write(data)
finally:
    os.close(master)
sys.exit(proc.wait())
' "$WORK_DIR/scan-progress.sql" "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory:)"
if ! grep -q '^true$' <<<"$BAR_RESULT" ||
   [[ "$BAR_RESULT" != *$'\rROOT scan 100%'* ]] ||
   [[ "$BAR_RESULT" == *'[SCAN_PROGRESS]'* ]] ||
   [[ "$(printf '%s' "$BAR_RESULT" | tr '\r' '\n' | grep -c '^ROOT scan 100%')" != 1 ]]; then
    echo "ROOT scan progress bar did not finish on one cumulative line: $BAR_RESULT" >&2
    exit 1
fi
echo "[OK] ROOT scan progress uses the standard DuckDB bar format without log spam" >&2

cat > "$WORK_DIR/structural-filter-long.sql" <<SQL
LOAD parquet;
SELECT count(*) = 1 AND min(vecHit_idx) = 3000 AND min(value) = 3000
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_max_values_per_entry := 1)
WHERE vecHit_idx = 3000;
SELECT count(*) = 2 AND sum(value) = 3001
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_max_values_per_entry := 1)
WHERE vecHit_idx IN (1, 3000);
SELECT count(*) = 0
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_max_values_per_entry := 1)
WHERE vecHit_idx = 5000;
SQL
STRUCTURAL_LONG_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/structural-filter-long.sql")"
if [[ "$STRUCTURAL_LONG_RESULT" != "$(printf 'true\ntrue\ntrue')" ]]; then
    echo "structural sparse filtering across ROOT pages failed: $STRUCTURAL_LONG_RESULT" >&2
    exit 1
fi

SPARSE_COUNTER_PROFILE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SET threads=1;
EXPLAIN ANALYZE SELECT vecHit_idx,value FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized',
    raw_validation_entries := 0)
WHERE vecHit_idx=3000;
SQL
)"
if [[ "$(profile_metric 'Serialized Values' <<<"$SPARSE_COUNTER_PROFILE" || true)" != 1 ||
      "$(profile_metric 'Decoded Values' <<<"$SPARSE_COUNTER_PROFILE" || true)" != 1 ||
      "$(profile_metric 'GetEntry Calls' <<<"$SPARSE_COUNTER_PROFILE" || true)" != 0 ]]; then
    echo "sparse index selection must decode exactly one value: $SPARSE_COUNTER_PROFILE" >&2
    exit 1
fi
for mode in object serialized auto; do
    FILTER_PARITY="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SET threads=4;
SELECT count(*)=3 AND sum(value)=6144 FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := '$mode', raw_validation_entries := 0)
WHERE vecHit_idx BETWEEN 2046 AND 2050 AND value%2=0;
SELECT count(*)=1 AND min(value)=3000 FROM read_root_dataset(
    '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := '$mode', raw_validation_entries := 0)
WHERE vecHit_idx IS NULL OR vecHit_idx=3000;
SQL
)"
    if [[ "$FILTER_PARITY" != $'true\ntrue' ]]; then
        echo "indexed scalar filter parity failed ($mode): $FILTER_PARITY" >&2
        exit 1
    fi
done
echo "[OK] sparse decoding, batched counters and index filter parity" >&2

cat > "$WORK_DIR/dataset-row-limit-chunks.sql" <<SQL
LOAD parquet;
SET threads = 10;
SELECT count(*) = 0
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized', row_limit := 0);
SELECT count(*) = 1 AND sum(value) = 0
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized', row_limit := 1);
SELECT count(*) = 2048 AND sum(value) = 2096128
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized', row_limit := 2048);
SELECT count(*) = 2049 AND sum(value) = 2098176
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized', row_limit := 2049);
SELECT count(*) = 4099 AND sum(value) = 8398851
FROM read_root_dataset('$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized', row_limit := 5000);
SELECT count(*) = 7 AND min(value) IS NOT NULL
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', row_limit := 7, max_open_files := 3,
    memory_budget_bytes := 1610612736)
WHERE vecHit_idx >= 0;
SELECT count(*) = 11 AND min(value) IS NOT NULL
FROM read_root_dataset('$WORK_DIR/index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', row_limit := 11, max_open_files := 3,
    memory_budget_bytes := 1610612736);
SQL
ROW_LIMIT_CHUNKS_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/dataset-row-limit-chunks.sql")"
if [[ "$ROW_LIMIT_CHUNKS_RESULT" != $'true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "dataset chunk row-limit regression failed: $ROW_LIMIT_CHUNKS_RESULT" >&2
    exit 1
fi
echo "[OK] dataset chunk row limits and multi-file output" >&2
# A controlled interruption after completed checkpoint segments must not force
# the indexed file to be processed again when resume := true is requested.
cat > "$WORK_DIR/checkpoint-interrupt.sql" <<SQL
LOAD parquet;
SELECT count(*) FROM root_build_index(
    '$WORK_DIR/serialized_page.root', 'Events', '/TestEvent/vecHit/u',
    '$WORK_DIR/checkpoint-resume-index',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_validation_entries := 0,
    index_threads := 1, bloom_bytes := 64, allow_partial := false
);
SQL
if ROOT4DUCKDB_TEST_FAIL_AFTER_INDEX=1 MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" \
    -csv -noheader :memory: < "$WORK_DIR/checkpoint-interrupt.sql" \
    >"$WORK_DIR/checkpoint-interrupt.out" 2>"$WORK_DIR/checkpoint-interrupt.err"; then
    echo "interrupted index build unexpectedly succeeded" >&2
    exit 1
fi
if ! grep -q 'ROOT index test interruption after durable checkpoints' "$WORK_DIR/checkpoint-interrupt.err" ||
    [[ -z "$(find "$WORK_DIR/checkpoint-resume-index/failed" -name checkpoint.json -print -quit)" ]]; then
    echo "failed to preserve complete ROOT index checkpoint" >&2
    exit 1
fi
RESUME_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
WITH status AS MATERIALIZED (
 SELECT * FROM root_build_index(
    '$WORK_DIR/serialized_page.root', 'Events', '/TestEvent/vecHit/u',
    '$WORK_DIR/checkpoint-resume-index',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_validation_entries := 0,
    index_threads := 1, bloom_bytes := 64,
    allow_partial := false, resume := true
 )
)
SELECT count(*) = 1 AND bool_and(status = 'OK') AND
       bool_and(message = 'recovered validated Parquet checkpoint') FROM status;
SELECT count(*) = 4099 AND min(value) = 0 AND max(value) = 4098
FROM read_root_dataset(
    '$WORK_DIR/checkpoint-resume-index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized'
);
SQL
)"
if [[ "$(printf '%s\n' "$RESUME_RESULT" | grep -c '^true$')" != "2" ]]; then
    echo "ROOT index checkpoint recovery failed: $RESUME_RESULT" >&2
    exit 1
fi
echo "[OK] index checkpoint resumed without reindexing the completed source file" >&2
# Corrupt a published checkpoint *before* recovery: checksum validation
# must quarantine the segment and rebuild the original ROOT file.
sed 's@checkpoint-resume-index@checkpoint-corrupt-index@g' \
    "$WORK_DIR/checkpoint-interrupt.sql" > "$WORK_DIR/checkpoint-corrupt.sql"
if ROOT4DUCKDB_TEST_FAIL_AFTER_INDEX=1 MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" \
    -csv -noheader :memory: < "$WORK_DIR/checkpoint-corrupt.sql" \
    >"$WORK_DIR/checkpoint-corrupt.out" 2>"$WORK_DIR/checkpoint-corrupt.err"; then
    echo "controlled corrupted checkpoint interruption unexpectedly succeeded" >&2
    exit 1
fi
CORRUPT_PARQUET="$(find "$WORK_DIR/checkpoint-corrupt-index/failed" -name root_baskets.parquet -print -quit)"
if [[ -z "$CORRUPT_PARQUET" ]]; then
    echo "missing committed checkpoint for corruption acceptance" >&2
    exit 1
fi
printf 'truncated-by-interruption' > "$CORRUPT_PARQUET"
CORRUPT_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
WITH rebuilt AS MATERIALIZED (
 SELECT * FROM root_build_index(
    '$WORK_DIR/serialized_page.root', 'Events', '/TestEvent/vecHit/u',
    '$WORK_DIR/checkpoint-corrupt-index',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized', raw_validation_entries := 0,
    index_threads := 1, bloom_bytes := 64,
    allow_partial := false, resume := true
 )
)
SELECT count(*) = 1 AND bool_and(status = 'OK') AND
       bool_and(message != 'recovered validated Parquet checkpoint') FROM rebuilt;
SELECT count(*) = 4099 FROM read_root_dataset(
    '$WORK_DIR/checkpoint-corrupt-index', '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', reader_mode := 'serialized'
);
SQL
)"
if [[ "$(printf '%s\n' "$CORRUPT_RESULT" | grep -c '^true$')" != "2" ]]; then
    echo "corrupt checkpoint was reused or not rebuilt: $CORRUPT_RESULT" >&2
    exit 1
fi
echo "[OK] incomplete/corrupted Parquet checkpoint quarantined and reindexed" >&2

EVO_BASE="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) FROM root_build_index(
    '$WORK_DIR/data/a.root', 'Events', '/TestEvent/run', '$WORK_DIR/index_evolve',
    dictionary := '$WORK_DIR/build/libTestEvent.so', catalog_mode := 'sqlite',
    index_threads := 1, allow_partial := false
) WHERE status='OK';
SELECT root_snapshot_id FROM read_parquet(
    '$WORK_DIR/index_evolve/warehouse/root_index/commits/data/*.parquet'
) WHERE state='COMMITTED' ORDER BY committed_at_ns DESC LIMIT 1;
SQL
)"
EVO_FIRST="$(printf '%s\n' "$EVO_BASE" | head -n 1)"
EVO_SNAPSHOT="$(printf '%s\n' "$EVO_BASE" | tail -n 1)"
if [[ "$EVO_FIRST" != "1" || ! "$EVO_SNAPSHOT" =~ ^[0-9]+$ ]]; then
    echo "invalid initial Iceberg index: $EVO_BASE" >&2
    exit 1
fi
cat > "$WORK_DIR/index-evolve.sql" <<SQL
LOAD parquet;
SELECT count(*) FROM root_build_index(
    '$WORK_DIR/data/a.root', 'Events', '/TestEvent/vecHit/u', '$WORK_DIR/index_evolve',
    dictionary := '$WORK_DIR/build/libTestEvent.so', catalog_mode := 'sqlite',
    update_mode := 'extend', resume := true, index_threads := 1, allow_partial := false
) WHERE status='OK';
SQL
if ROOT4DUCKDB_TEST_FAIL_AFTER_INDEX=1 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" \
    -csv -noheader :memory: < "$WORK_DIR/index-evolve.sql" \
    >"$WORK_DIR/index-evolve-interrupted.log" 2>&1; then
    echo "interrupted ROOT path extension unexpectedly succeeded" >&2
    exit 1
fi
EVO_OLD="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*)=3 AND sum(value)=303 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/run', dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SQL
)"
if [[ "$EVO_OLD" != "true" ]]; then
    echo "interrupted extension damaged original ROOT path" >&2
    exit 1
fi
EVO_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
WITH built AS MATERIALIZED (
    SELECT * FROM root_build_index(
        '$WORK_DIR/data/a.root', 'Events', '/TestEvent/vecHit/u', '$WORK_DIR/index_evolve',
        dictionary := '$WORK_DIR/build/libTestEvent.so', catalog_mode := 'sqlite',
        update_mode := 'extend', resume := true, index_threads := 1, allow_partial := false
    )
)
SELECT count(*)=1 AND bool_and(status='OK')
    AND bool_and(message='recovered validated Parquet checkpoint; reused 1 paths') FROM built;
SELECT count(*)=3 AND sum(value)=303 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/run', dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(*)>0 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/vecHit/u', dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(*)=3 AND sum(value)=303 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/run',
    dictionary := '$WORK_DIR/build/libTestEvent.so', snapshot_id := '$EVO_SNAPSHOT'
);
SELECT count(DISTINCT root_snapshot_id)=2 FROM read_parquet(
    '$WORK_DIR/index_evolve/warehouse/root_index/commits/data/*.parquet'
) WHERE state='COMMITTED';
SQL
)"
if [[ "$(printf '%s\n' "$EVO_RESULT" | grep -c '^true$')" != "5" ]]; then
    echo "ROOT index extension/recovery failed: $EVO_RESULT" >&2
    exit 1
fi
if ! grep -q 'ROOT index test interruption after durable checkpoints' "$WORK_DIR/index-evolve-interrupted.log"; then
    echo "ROOT path extension did not reach its checkpoint interruption" >&2
    cat "$WORK_DIR/index-evolve-interrupted.log" >&2
    exit 1
fi
sed 's/resume := true/resume := false/' "$WORK_DIR/index-evolve.sql" > "$WORK_DIR/index-evolve-duplicate.sql"
if "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: \
    < "$WORK_DIR/index-evolve-duplicate.sql" >"$WORK_DIR/index-evolve-duplicate.log" 2>&1; then
    echo "duplicate indexed ROOT path unexpectedly succeeded without resume" >&2
    exit 1
fi
if ! grep -q 'ROOT path is already indexed' "$WORK_DIR/index-evolve-duplicate.log"; then
    cat "$WORK_DIR/index-evolve-duplicate.log" >&2
    exit 1
fi
EVO_RETRY="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -bail -csv -noheader :memory: <<SQL
LOAD parquet;
WITH built AS MATERIALIZED (
    SELECT * FROM root_build_index(
        '$WORK_DIR/data/a.root', 'Events', '/TestEvent/vecHit/u', '$WORK_DIR/index_evolve',
        dictionary := '$WORK_DIR/build/libTestEvent.so', catalog_mode := 'sqlite',
        update_mode := 'extend', resume := true, index_threads := 1, allow_partial := false
    )
)
SELECT count(*)=1 AND bool_and(status='OK') AND bool_and(message='reused ROOT index fragments') FROM built;
SELECT count(DISTINCT root_snapshot_id)=2 FROM root_iceberg_metadata_scan('$WORK_DIR/index_evolve','commits',0,[]::VARCHAR[],[]::VARCHAR[])
WHERE state='COMMITTED';
SQL
)"
if [[ "$EVO_RETRY" != $(printf 'true\ntrue') ]]; then
    echo "committed ROOT extension retry was not a no-op: $EVO_RETRY" >&2
    exit 1
fi
cat > "$WORK_DIR/index-evolve-publish.sql" <<SQL
LOAD parquet;
SELECT count(*) FROM root_build_index(
    '$WORK_DIR/data/a.root', 'Events', '/TestEvent/flags', '$WORK_DIR/index_evolve',
    dictionary := '$WORK_DIR/build/libTestEvent.so', catalog_mode := 'sqlite',
    update_mode := 'extend', resume := true, index_threads := 1, allow_partial := false
) WHERE status='OK';
SQL
if ROOT4DUCKDB_TEST_FAIL_AFTER_ICEBERG_TABLE=baskets "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" \
    -csv -noheader :memory: < "$WORK_DIR/index-evolve-publish.sql" \
    >"$WORK_DIR/index-evolve-publish-interrupted.log" 2>&1; then
    echo "partial Iceberg publication unexpectedly succeeded" >&2
    exit 1
fi
EVO_PARTIAL="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*)=3 AND sum(value)=303 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/run', dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(DISTINCT root_snapshot_id)=2 FROM read_parquet(
    '$WORK_DIR/index_evolve/warehouse/root_index/commits/data/*.parquet'
) WHERE state='COMMITTED';
SQL
)"
if [[ "$(printf '%s\n' "$EVO_PARTIAL" | grep -c '^true$')" != "2" ]]; then
    echo "uncommitted Iceberg generation became visible: $EVO_PARTIAL" >&2
    exit 1
fi
EVO_RECOVER="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
WITH built AS MATERIALIZED (
    SELECT * FROM root_build_index(
        '$WORK_DIR/data/a.root', 'Events', '/TestEvent/flags', '$WORK_DIR/index_evolve',
        dictionary := '$WORK_DIR/build/libTestEvent.so', catalog_mode := 'sqlite',
        update_mode := 'extend', resume := true, index_threads := 1, allow_partial := false
    )
)
SELECT count(*)=1 AND bool_and(status='OK')
    AND bool_and(message='recovered validated Parquet checkpoint; reused 2 paths') FROM built;
SELECT count(*)=3 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/flags', dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(*)=3 AND sum(value)=303 FROM read_root_dataset(
    '$WORK_DIR/index_evolve', '/TestEvent/run', dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(DISTINCT root_snapshot_id)=3 FROM read_parquet(
    '$WORK_DIR/index_evolve/warehouse/root_index/commits/data/*.parquet'
) WHERE state='COMMITTED';
SQL
)"
if [[ "$(printf '%s\n' "$EVO_RECOVER" | grep -c '^true$')" != "4" ]]; then
    echo "Iceberg multi-table commit replay failed: $EVO_RECOVER" >&2
    exit 1
fi
echo "[OK] Iceberg path evolution, previous snapshots and interrupted publication replay" >&2


# The common RootPathReader object page uses reusable numeric scratch buffers.
# Compare every indexed tuple across multiple 2048-row pages against serialized.
OBJECT_NUMERIC_PAGE_PARITY="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
WITH object_rows AS MATERIALIZED (
    SELECT event_fk, entry_id, vecHit_idx, value
    FROM read_root_dataset(
        '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        reader_mode := 'object'
    )
), serialized_rows AS MATERIALIZED (
    SELECT event_fk, entry_id, vecHit_idx, value
    FROM read_root_dataset(
        '$WORK_DIR/serialized_pager_index', '/TestEvent/vecHit/u',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        reader_mode := 'serialized', raw_max_values_per_entry := 1
    )
)
SELECT (SELECT count(*) FROM object_rows) = 4099
       AND NOT EXISTS (SELECT * FROM object_rows EXCEPT ALL SELECT * FROM serialized_rows)
       AND NOT EXISTS (SELECT * FROM serialized_rows EXCEPT ALL SELECT * FROM object_rows);
SQL
)"
if [[ "$OBJECT_NUMERIC_PAGE_PARITY" != "true" ]]; then
    echo "common ROOT numeric object page differs from serialized tuple oracle: $OBJECT_NUMERIC_PAGE_PARITY" >&2
    exit 1
fi
echo "[OK] common ROOT object numeric page matches 4099 serialized indexed tuples" >&2

# Regression: virtual index columns must remain correct after a 4099-value
# entry crosses multiple SQL chunks; compare strict serialized and object rows.
cat > "$WORK_DIR/direct-large-index-projection.sql" <<SQL
WITH
object_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'object'
    )
),
serialized_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized',
        raw_validation_entries := 0
    )
)
SELECT (SELECT count(*) FROM serialized_rows) = 4099
       AND (SELECT sum(vecHit_idx) FROM serialized_rows) = 8398851
       AND (SELECT sum(u) FROM serialized_rows) = 8398851
       AND NOT EXISTS (SELECT * FROM object_rows EXCEPT ALL SELECT * FROM serialized_rows)
       AND NOT EXISTS (SELECT * FROM serialized_rows EXCEPT ALL SELECT * FROM object_rows);
SQL
LARGE_INDEX_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/direct-large-index-projection.sql")"
if [[ "$LARGE_INDEX_RESULT" != "true" ]]; then
    echo "direct cached index lookup diverged across ROOT object/serialized chunks: $LARGE_INDEX_RESULT" >&2
    exit 1
fi
echo "[OK] 4099-row direct virtual indexes match ROOT object and serialized readers" >&2
DIRECT_COMPACT_PARITY="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
WITH oracle AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id FROM read_root(
        '$WORK_DIR/serialized_page.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'object')
), actual AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id FROM read_root(
        '$WORK_DIR/serialized_page.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized', raw_validation_entries := 0)
    WHERE vecHit_idx BETWEEN 1023 AND 4097
)
SELECT (SELECT count(*) FROM actual) = 3075
   AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM oracle WHERE vecHit_idx BETWEEN 1023 AND 4097)
   AND NOT EXISTS (SELECT * FROM oracle WHERE vecHit_idx BETWEEN 1023 AND 4097 EXCEPT ALL SELECT * FROM actual);
SQL
)"
if [[ "$DIRECT_COMPACT_PARITY" != "true" ]]; then
    echo "in-place selected numeric compaction differs across output chunks: $DIRECT_COMPACT_PARITY" >&2
    exit 1
fi
echo "[OK] in-place compaction preserves 3075 exact multi-column tuples across output chunks" >&2


# Single projected fixed-member relation must stream from the shared numeric
# reader in at least three bounded pages, without ROOT object fallback.
DIRECT_PAGED_PROFILE="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD '$ROOT_EXTENSION';
EXPLAIN ANALYZE
SELECT sum(u) FROM read_root(
    '$WORK_DIR/serialized_page.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized', raw_validation_entries := 0,
    raw_max_values_per_entry := 1
) WHERE entry_id = 0;
SQL
)"
DIRECT_PAGED_CALLS="$(profile_metric 'Serialized Page Calls' <<<"$DIRECT_PAGED_PROFILE" || true)"
DIRECT_PAGED_OBJECT="$(profile_metric 'Object Fallback Entries' <<<"$DIRECT_PAGED_PROFILE" || true)"
if [[ -z "$DIRECT_PAGED_CALLS" || "$DIRECT_PAGED_CALLS" -lt 3 ||
      "$DIRECT_PAGED_OBJECT" != "0" ]]; then
    echo "direct relation bypassed shared serialized numeric pages: $DIRECT_PAGED_PROFILE" >&2
    exit 1
fi
echo "[OK] direct single-field FIXED_MEMBER uses shared bounded numeric pages" >&2

# The selected semantic relation has two scalar siblings with identical
# vecHit_idx coordinates. Both must stream in lockstep across 4099 values,
# preserving complete rows across SQL vector boundaries.
DIRECT_MULTI_PAGED_PARITY="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
WITH object_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'object'
    )
), serialized_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized', raw_validation_entries := 0
    )
), auto_rows AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'auto', raw_validation_entries := 0
    )
)
SELECT (SELECT count(*) FROM serialized_rows) = 4099
       AND (SELECT count(*) FROM auto_rows) = 4099
       AND NOT EXISTS (SELECT * FROM object_rows EXCEPT ALL SELECT * FROM serialized_rows)
       AND NOT EXISTS (SELECT * FROM serialized_rows EXCEPT ALL SELECT * FROM object_rows)
       AND NOT EXISTS (SELECT * FROM object_rows EXCEPT ALL SELECT * FROM auto_rows)
       AND NOT EXISTS (SELECT * FROM auto_rows EXCEPT ALL SELECT * FROM object_rows);
SQL
)"
if [[ "$DIRECT_MULTI_PAGED_PARITY" != "true" ]]; then
    echo "paged multi-column ROOT relation differs from object oracle: $DIRECT_MULTI_PAGED_PARITY" >&2
    exit 1
fi
DIRECT_MULTI_PAGED_PROFILE="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
EXPLAIN ANALYZE
SELECT sum(u), min(exact_id)
FROM read_root(
    '$WORK_DIR/serialized_page.root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_prefix := '/TestEvent/vecHit',
    reader_mode := 'serialized', raw_validation_entries := 0
)
WHERE entry_id = 0;
SQL
)"
DIRECT_MULTI_PAGES="$(profile_metric 'Serialized Multi-Column Pages' <<<"$DIRECT_MULTI_PAGED_PROFILE" || true)"
DIRECT_MULTI_OBJECT="$(profile_metric 'Object Fallback Entries' <<<"$DIRECT_MULTI_PAGED_PROFILE" || true)"
if [[ -z "$DIRECT_MULTI_PAGES" || "$DIRECT_MULTI_PAGES" -lt 3 ||
      "$DIRECT_MULTI_OBJECT" != "0" ]]; then
    echo "direct scalar siblings did not stream synchronized pages: $DIRECT_MULTI_PAGED_PROFILE" >&2
    exit 1
fi
echo "[OK] direct two-column ROOT relation streams 4099 exact indexed tuples in common pages" >&2

SELECTED_PAGED_PARITY="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
WITH oracle AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id
    FROM read_root('$WORK_DIR/serialized_page.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
                   path_prefix := '/TestEvent/vecHit', reader_mode := 'object')
    WHERE u > 4090
), actual AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u, exact_id
    FROM read_root('$WORK_DIR/serialized_page.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
                   path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized',
                   raw_validation_entries := 0, raw_max_values_per_entry := 1)
    WHERE u > 4090
)
SELECT (SELECT count(*) FROM actual) = 8 AND (SELECT sum(u) FROM actual) = 32756
       AND NOT EXISTS (SELECT * FROM oracle EXCEPT ALL SELECT * FROM actual)
       AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM oracle);
SQL
)"
if [[ "$SELECTED_PAGED_PARITY" != "true" ]]; then
    echo "selected serialized numeric page rows differ from ROOT oracle: $SELECTED_PAGED_PARITY" >&2
    exit 1
fi
SELECTED_PAGED_PROFILE="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
EXPLAIN ANALYZE
SELECT sum(u), count(exact_id)
FROM read_root('$WORK_DIR/serialized_page.root', dictionary := '$WORK_DIR/build/libTestEvent.so',
               path_prefix := '/TestEvent/vecHit', reader_mode := 'serialized',
               raw_validation_entries := 0, raw_max_values_per_entry := 1)
WHERE u > 4090;
SQL
)"
SELECTED_PAGED_CALLS="$(profile_metric 'Serialized Page Calls' <<<"$SELECTED_PAGED_PROFILE" || true)"
SELECTED_PAGED_FALLBACK="$(profile_metric 'Object Fallback Entries' <<<"$SELECTED_PAGED_PROFILE" || true)"
if [[ -z "$SELECTED_PAGED_CALLS" || "$SELECTED_PAGED_CALLS" -lt 2 ||
      "$SELECTED_PAGED_FALLBACK" != "0" ]]; then
    echo "selected serialized relation bypassed numeric pages: $SELECTED_PAGED_PROFILE" >&2
    exit 1
fi
echo "[OK] selected serialized filters use bounded pages and match ROOT coordinates" >&2

# Evaluate event-only predicates once per ROOT page; retain nested row semantics.
cat > "$WORK_DIR/direct-entry-filter-partition.sql" <<SQL
LOAD '$ROOT_EXTENSION';
WITH oracle AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit/params/Cov',
        reader_mode := 'object'
    )
    WHERE entry_id < 2 AND Cov_idx = 1 AND Cov > 0
), actual AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, params_idx, Cov_idx, Cov
    FROM read_root(
        '$WORK_DIR/data/ancestor.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit/params/Cov',
        reader_mode := 'serialized', raw_validation_entries := 0
    )
    WHERE entry_id < 2 AND Cov_idx = 1 AND Cov > 0
)
SELECT (SELECT count(*) FROM actual) > 0
       AND NOT EXISTS (SELECT * FROM oracle EXCEPT ALL SELECT * FROM actual)
       AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM oracle);
WITH oracle AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'object'
    )
    WHERE entry_id = 0 AND vecHit_idx BETWEEN 1023 AND 3073 AND u > 1024
), actual AS MATERIALIZED (
    SELECT entry_id, vecHit_idx, u
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized', raw_validation_entries := 0
    )
    WHERE entry_id = 0 AND vecHit_idx BETWEEN 1023 AND 3073 AND u > 1024
)
SELECT (SELECT count(*) FROM actual) = 2049
       AND NOT EXISTS (SELECT * FROM oracle EXCEPT ALL SELECT * FROM actual)
       AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM oracle);
-- Filtering a virtual index must work even when the index is not projected.
WITH oracle AS MATERIALIZED (
    SELECT u
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit', reader_mode := 'object'
    )
    WHERE entry_id = 0 AND vecHit_idx BETWEEN 1023 AND 3073 AND u > 1024
), actual AS MATERIALIZED (
    SELECT u
    FROM read_root(
        '$WORK_DIR/serialized_page.root',
        dictionary := '$WORK_DIR/build/libTestEvent.so',
        path_prefix := '/TestEvent/vecHit',
        reader_mode := 'serialized', raw_validation_entries := 0
    )
    WHERE entry_id = 0 AND vecHit_idx BETWEEN 1023 AND 3073 AND u > 1024
)
SELECT (SELECT count(*) FROM actual) = 2049
       AND NOT EXISTS (SELECT * FROM oracle EXCEPT ALL SELECT * FROM actual)
       AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM oracle);
SQL
DIRECT_ENTRY_FILTER_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/direct-entry-filter-partition.sql")"
if [[ $(grep -c '^true$' <<< "$DIRECT_ENTRY_FILTER_RESULT") -ne 3 ]]; then
    echo "direct event/value filter parity failed: $DIRECT_ENTRY_FILTER_RESULT" >&2
    exit 1
fi
echo "[OK] direct event-only and per-value filters preserve exact tuples" >&2

cat > "$WORK_DIR/catalog-publication.sql" <<SQL
LOAD parquet;
CREATE TEMP TABLE publication_status AS
SELECT *
FROM root_build_index(
    '$WORK_DIR/data/a.root',
    'Events',
    '["/TestEvent/run","/TestEvent/vecHit/u","/TestEvent/mapScore/key"]',
    '$WORK_DIR/published_root',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    index_threads := 1,
    bloom_bytes := 64,
    allow_partial := false
);
SELECT count(*) = 1 AND bool_and(published) AND min(publish_mode) = 'sqlite-local'
       AND contains(min(message), '3 logical paths')
FROM publication_status
WHERE status = 'OK';
SELECT (SELECT count(*) FROM root_iceberg_metadata_scan('$WORK_DIR/published_root','files',0,[]::VARCHAR[],[]::VARCHAR[])) = 3
       AND (SELECT count(*) FROM root_iceberg_metadata_scan('$WORK_DIR/published_root','schemas',0,[]::VARCHAR[],[]::VARCHAR[])) = 3
       AND (SELECT count(*) FROM root_iceberg_metadata_scan('$WORK_DIR/published_root','access',0,[]::VARCHAR[],[]::VARCHAR[])) >= 5
       AND (SELECT count(*) FROM root_iceberg_metadata_scan('$WORK_DIR/published_root','baskets',0,[]::VARCHAR[],[]::VARCHAR[])) >= 3
       AND (SELECT count(*) FROM root_iceberg_metadata_scan('$WORK_DIR/published_root','commits',0,[]::VARCHAR[],[]::VARCHAR[]) WHERE state='COMMITTED') = 1;
SELECT count(*) = 5 AND abs(sum(value) - 53.0) < 0.00001
FROM read_root_dataset(
    '$WORK_DIR/published_root',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(*) = 6 AND abs(sum(value) - 9.0) < 0.00001
FROM read_root_dataset(
    '$WORK_DIR/published_root',
    '/TestEvent/mapScore/key',
    dictionary := '$WORK_DIR/build/libTestEvent.so'
);
SELECT count(*) = 1 AND min(event_fk) = 2 AND max(event_fk) = 2 AND sum(value) = 11
FROM read_root_dataset(
    '$WORK_DIR/published_root',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_predicates := '[{"path":"/TestEvent/run","op":"=","value":102},{"path":"/TestEvent/vecHit/u","op":">","value":10,"quantifier":"any"}]'
);
-- Predicate and selected-value projections may share a physical ROOT basket.
-- Strict serialized mode must preserve event-level ANY semantics without GetEntry.
SELECT count(*) = 1 AND min(event_fk) = 2 AND max(event_fk) = 2 AND sum(value) = 11
FROM read_root_dataset(
    '$WORK_DIR/published_root',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized',
    path_predicates := '[{"path":"/TestEvent/run","op":"=","value":102},{"path":"/TestEvent/vecHit/u","op":">","value":10,"quantifier":"any"}]'
);
SELECT count(*) = 3 AND sum(value) = 41 AND min(vecHit_idx) = 0 AND max(vecHit_idx) = 3
FROM read_root_dataset(
    '$WORK_DIR/published_root',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    reader_mode := 'serialized',
    path_predicates := '[{"path":"/TestEvent/vecHit/u","op":">","value":10,"quantifier":"matching"}]'
);
EXPLAIN ANALYZE
SELECT *
FROM read_root_dataset(
    '$WORK_DIR/published_root',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    path_predicates := '[{"path":"/TestEvent/run","op":">=","value":100},{"path":"/TestEvent/vecHit/u","op":">","value":10}]'
);
SQL

PUBLICATION_RESULT="$(MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: < "$WORK_DIR/catalog-publication.sql")"
PUBLICATION_HEAD="$(printf '%s\n' "$PUBLICATION_RESULT" | head -n 6)"
if [[ "$PUBLICATION_HEAD" != $'true\ntrue\ntrue\ntrue\ntrue\ntrue' ]]; then
    echo "unexpected catalog-publication result: $PUBLICATION_RESULT" >&2
    exit 1
fi
PATH_PREDICATE_INDEXES="$(profile_metric 'Path Predicate Indexes' <<<"$PUBLICATION_RESULT" || true)"
PREDICATE_CANDIDATE_INTERVALS="$(profile_metric 'Predicate Candidate Intervals' <<<"$PUBLICATION_RESULT" || true)"
PREDICATE_INTERSECTIONS="$(profile_metric 'Predicate Intersections' <<<"$PUBLICATION_RESULT" || true)"
PATH_PREDICATE_SECTION_READS="$(profile_metric 'Section Reads' <<<"$PUBLICATION_RESULT" || true)"
PATH_PREDICATE_PLANNER_BYTES="$(profile_metric 'Planner Arena Bytes' <<<"$PUBLICATION_RESULT" || true)"
if [[ "$PATH_PREDICATE_INDEXES" != "2" || -z "$PREDICATE_CANDIDATE_INTERVALS" ||
      "$PREDICATE_CANDIDATE_INTERVALS" -le 0 || "$PREDICATE_INTERSECTIONS" != "1" ||
      "$PATH_PREDICATE_SECTION_READS" != "0" || -z "$PATH_PREDICATE_PLANNER_BYTES" ||
      "$PATH_PREDICATE_PLANNER_BYTES" -le 0 ]]; then
    echo "multi-path predicate planner/read deferral regression: $PUBLICATION_RESULT" >&2
    exit 1
fi

# Freshness must be checked before pruning (including Bloom pruning) and
# before the metadata-only COUNT(*) fast path. Modify only a generated fixture
# after all ordinary index tests have completed.
touch -m -d '2030-01-01 00:00:00 UTC' "$WORK_DIR/data/a.root"

cat > "$WORK_DIR/stale-index-count.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', require_fresh_index := true
);
SQL
if MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/stale-index-count.sql" > "$WORK_DIR/stale-index-count.log" 2>&1; then
    echo "COUNT(*) accepted stale ROOT index metadata" >&2
    exit 1
fi
if ! grep -q 'ROOT file mtime changed after indexing' "$WORK_DIR/stale-index-count.log"; then
    echo "stale COUNT(*) failed for an unexpected reason" >&2
    cat "$WORK_DIR/stale-index-count.log" >&2
    exit 1
fi

cat > "$WORK_DIR/stale-index-pruning.sql" <<SQL
LOAD parquet;
SELECT count(*)
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so', require_fresh_index := true
)
WHERE value IN (-999999.0);
SQL
if MALLOC_CHECK_=3 "$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: \
    < "$WORK_DIR/stale-index-pruning.sql" > "$WORK_DIR/stale-index-pruning.log" 2>&1; then
    echo "pruned dataset scan accepted stale ROOT index metadata" >&2
    exit 1
fi
if ! grep -q 'ROOT file mtime changed after indexing' "$WORK_DIR/stale-index-pruning.log"; then
    echo "stale pruning scan failed for an unexpected reason" >&2
    cat "$WORK_DIR/stale-index-pruning.log" >&2
    exit 1
fi

# Explicit opt-out remains available for intentional use of stored metadata.
STALE_OVERRIDE_RESULT="$("$DUCKDB_BIN" "${DUCKDB_ARGS[@]}" -csv -noheader :memory: <<SQL
LOAD parquet;
SELECT count(*) = 11
FROM read_root_dataset(
    '$WORK_DIR/index',
    '/TestEvent/vecHit/u',
    dictionary := '$WORK_DIR/build/libTestEvent.so',
    require_fresh_index := false
);
SQL
)"
if [[ "$STALE_OVERRIDE_RESULT" != "true" ]]; then
    echo "explicit require_fresh_index := false did not preserve metadata COUNT(*)" >&2
    exit 1
fi

echo "ROOT4DuckDB integration test passed: direct=$DIRECT_RESULT scalar=$SCALAR_RESULT lakehouse=$QUERY_RESULT fixed=$FIXED_ARRAY_RESULT multidim=$MULTIDIM_RESULT inherited=$INHERITED_RESULT ancestor=$ANCESTOR_RESULT mixed=$MIXED_LAYOUT_RESULT publication=$PUBLICATION_RESULT"
