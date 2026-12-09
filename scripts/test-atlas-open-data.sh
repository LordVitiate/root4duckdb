#!/usr/bin/env bash
set -euo pipefail
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ $# != 1 ]]; then
    echo "Usage: $0 <PHYSLITE ROOT file>" >&2
    exit 2
fi
export R4D_ATLAS_FILE="$1"
EXT="${R4D_EXT:-$PROJECT_DIR/build/release/extension/root/root.duckdb_extension}"
EXT_SQL="${EXT//\'/\'\'}"
RESULT="$(bash "$PROJECT_DIR/run-duckdb.sh" -unsigned -bail -csv -noheader \
    -cmd "LOAD '$EXT_SQL';" :memory: <<'SQL'
SELECT count(*)=1 FROM root_describe(getenv('R4D_ATLAS_FILE'),'/')
WHERE path='/CollectionTree' AND kind='TREE';
SELECT count(*)>0 AND count(*) FILTER (WHERE starts_with(path,'/CollectionTree/AnalysisMuons'))>0
    AND count(*) FILTER (WHERE starts_with(path,'/CollectionTree/EventInfo'))>0
FROM root_describe(getenv('R4D_ATLAS_FILE'),'/CollectionTree');
SELECT count(*)=1 AND bool_and(name='value' AND kind='PRIMITIVE' AND root_type='float')
FROM root_describe(getenv('R4D_ATLAS_FILE'),'/CollectionTree/AnalysisMuonsAuxDyn/pt');
SELECT count(*)=1 AND min(entry_id)=2 AND min(pt_idx)=0 AND min(value)=9835.96875::FLOAT
FROM read_root(getenv('R4D_ATLAS_FILE'),path_prefix:='/CollectionTree/AnalysisMuonsAuxDyn/pt',
    reader_mode:='serialized') WHERE entry_id<8;
SQL
)"
if [[ "$RESULT" != $'true\ntrue\ntrue\ntrue' ]]; then
    echo "[FAIL] ATLAS physical metadata: $RESULT" >&2
    exit 1
fi
echo '[OK] ATLAS physical metadata and primitive vector relation'
