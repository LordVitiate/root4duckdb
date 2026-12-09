#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ $# != 3 ]]; then
    echo "Usage: $0 <physical-browse-mdst> <legacy-refs-mdst> <compat-dictionary.so>" >&2
    exit 2
fi
export R4D_LHCB_BROWSE="$1" R4D_LHCB_REFS="$2" R4D_LHCB_DICT="$3"
EXT="${R4D_EXT:-$PROJECT_DIR/build/release/extension/root/root.duckdb_extension}"
[[ -f "$EXT" ]] || { echo "Missing extension" >&2; exit 2; }
if [[ ! -s "$R4D_LHCB_DICT" ]]; then
    (cd "$PROJECT_DIR" && bash examples/lhcb-run1-compat/build.sh "$R4D_LHCB_DICT")
fi
test -s "$R4D_LHCB_DICT"
EXT_SQL="${EXT//\'/\'\'}"
WORK="$(mktemp -d /tmp/r4d-lhcb-regression.XXXXXX)"
FAILURES=0

run_check() {
    local label="$1" sql="$2" check_noise="$3" status=0
    bash "$PROJECT_DIR/run-duckdb.sh" -unsigned -bail -csv -noheader \
        -cmd "LOAD '$EXT_SQL';" :memory: -c "$sql" > "$WORK/$label.out" 2> "$WORK/$label.err" || status=$?
    if [[ "$status" != 0 || "$(cat "$WORK/$label.out")" != true ]]; then
        echo "[FAIL] $label exit=$status stdout=$(cat "$WORK/$label.out")" >&2
        FAILURES=$((FAILURES + 1))
    elif [[ "$check_noise" == yes ]] && grep -Eiq \
        'Missing FileEntry|requested to autoload|autopars(e|ing)|dictionary payload: fatal error|no dictionary for class|fatal error:.*file not found' \
        "$WORK/$label.err"; then
        echo "[FAIL] $label: physical schema returned, but dictionary/autoload diagnostics remain" >&2
        FAILURES=$((FAILURES + 1))
    else
        echo "[OK] $label"
        return
    fi
    head -n 25 "$WORK/$label.err" >&2
}

run_check issue63-root "SELECT count(*) = 3 FROM root_describe(getenv('R4D_LHCB_BROWSE'), '/')
WHERE kind='TREE' AND path IN ('/Event','/FileRecords','/Refs');" yes

run_check issue63-event "SELECT count(*) = 3 FROM root_describe(getenv('R4D_LHCB_BROWSE'), '/Event')
WHERE (name,root_type) IN (('_Event_Bhadron_pPhys_Particles','LHCb::PackedParticles'),
    ('_Event_Bhadron_pPhys_Vertices','LHCb::PackedVertices'),('_Event_Strip_pPhys_DecReports','LHCb::PackedDecReport'));" yes

run_check issue65-refs "SELECT count(*)=3115 AND count(DISTINCT entry_id)=3115
    AND min(entry_id)=0 AND max(entry_id)=3114 AND count(Links)=3115
    AND list(Links ORDER BY entry_id) FILTER (WHERE entry_id<4)=['/Rec','/Trigger','/Strip','/Bhadron']
FROM read_root(getenv('R4D_LHCB_REFS'), path_prefix:='/Refs/Links');" no

run_check issue64-semantic "SELECT count(*)=5 AND count(*) FILTER (WHERE
    (name,kind) IN (('m_daughters','CONTAINER'),('m_extra','CONTAINER'),('m_vect','CONTAINER'),
                    ('m_packingVersion','PRIMITIVE'),('m_version','PRIMITIVE')))=5
FROM root_describe(getenv('R4D_LHCB_REFS'), '/LHCb::PackedParticles', dictionary:=getenv('R4D_LHCB_DICT'));" no

if (( FAILURES )); then
    echo "[FAIL] $FAILURES checks failed; logs: $WORK" >&2
    exit 1
fi
rm -rf -- "$WORK"
echo "[OK] LHCb Open Data regressions"
