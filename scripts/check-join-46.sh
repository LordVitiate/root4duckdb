#!/usr/bin/env bash
set -euo pipefail
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CAT="${ROOT4DUCKDB_JOIN_CATALOG:-/eos/experiment/compass/scratch/SSS/bakur_hodo/all_periods/hodo_w02_100/iceberg}"
DICT="${ROOT4DUCKDB_JOIN_DICTIONARY:-/eos/experiment/compass/scratch/SSS/ontop-test/phast.8.051/lib/libPhast.so}"
[[ -e "$CAT" && -f "$DICT" ]] || { echo "missing W02 catalog or PHAST dictionary" >&2; exit 2; }
RESULT="$("$PROJECT_DIR/run-duckdb.sh" -unsigned -bail -csv -noheader :memory: <<SQL
LOAD '$PROJECT_DIR/build/release/extension/root/root.duckdb_extension';
SET threads=1;
CREATE TEMP VIEW h AS SELECT event_fk, vecHit_idx, value
FROM read_root_dataset('$CAT', '/PaEvent/vecHit/idet', dictionary := '$DICT', reader_mode := 'serialized')
WHERE event_fk=74380428;
CREATE TEMP VIEW w AS SELECT event_fk, vecHit_idx, vecDigits_idx, value
FROM read_root_dataset('$CAT', '/PaEvent/vecHit/vecDigits/iWire', dictionary := '$DICT', reader_mode := 'serialized')
WHERE event_fk=74380428;
SELECT 'keys', count(*)=6 FROM (SELECT event_fk,vecHit_idx FROM h) a
JOIN (SELECT event_fk,vecHit_idx FROM w) b USING(event_fk,vecHit_idx);
SELECT 'hit_payload', count(*)=6 AND sum(a.value)=889 FROM h a
JOIN (SELECT event_fk,vecHit_idx FROM w) b USING(event_fk,vecHit_idx);
SELECT 'wire_payload', count(*)=6 AND sum(b.value)=91 FROM
(SELECT event_fk,vecHit_idx FROM h) a JOIN w b USING(event_fk,vecHit_idx);
SELECT 'both_payload', count(*)=6 AND sum(a.value)=889 AND sum(b.value)=91 AND sum(b.vecDigits_idx)=0
FROM h a JOIN w b USING(event_fk,vecHit_idx);
WITH a AS MATERIALIZED (SELECT * FROM h), b AS MATERIALIZED (SELECT * FROM w),
expected AS (SELECT a.event_fk,a.vecHit_idx,a.value AS idet,b.vecDigits_idx,b.value AS iWire
             FROM a JOIN b USING(event_fk,vecHit_idx)),
actual AS (SELECT a.event_fk,a.vecHit_idx,a.value AS idet,b.vecDigits_idx,b.value AS iWire
           FROM h a JOIN w b USING(event_fk,vecHit_idx))
SELECT 'oracle', (SELECT count(*) FROM expected)=6
AND NOT EXISTS (SELECT * FROM expected EXCEPT ALL SELECT * FROM actual)
AND NOT EXISTS (SELECT * FROM actual EXCEPT ALL SELECT * FROM expected);
SQL
)" || { echo "$RESULT"; exit 1; }
printf '%s\n' "$RESULT" | grep -E '^(keys|hit_payload|wire_payload|both_payload|oracle),' || true
PASSED="$(printf '%s\n' "$RESULT" | grep -Ec '^(keys|hit_payload|wire_payload|both_payload|oracle),true$' || true)"
[[ "$PASSED" == 5 ]] || { echo "W02 two-key HASH_JOIN regression remains: $PASSED/5 controls passed" >&2; exit 1; }
echo "[OK] W02 two-key HASH_JOIN produces complete matching payloads"
