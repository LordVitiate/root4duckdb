import itertools
import re
import subprocess
import sys
from pathlib import Path


def literal(value):
    return "'" + str(value).replace("'", "''") + "'"


work = Path(sys.argv[1])
command = [sys.argv[2], *sys.argv[3:], "-csv", "-noheader", ":memory:"]
dictionary = literal(work / "build/libTestEvent.so")
deep_path = "/TestEvent/vecLayer/groups/hits/refs/value"
deep_index = literal(work / "index_aggregate_depth")
sql = [
    "LOAD parquet;",
    f"""SELECT count(*)=1 AND sum(flattened_values)=12 FROM root_build_index({literal(work / 'data/ancestor.root')},'Events',
        {literal(deep_path)},{deep_index},dictionary:={dictionary},reader_mode:='object',
        catalog_mode:='sqlite',index_threads:=1,bloom_bytes:=64,allow_partial:=false) WHERE status='OK';""",
]
cases = []


def scan(index, path, mode):
    return f"read_root_dataset({literal(work / index)},{literal(path)},dictionary:={dictionary},reader_mode:={literal(mode)})"


def case(name, query, threads=4, optimized=True):
    if name in {item[0] for item in cases}:
        raise ValueError(name)
    cases.append((name, optimized))
    sql.extend([
        f"SELECT {literal('CASE:' + name)};",
        f"SET threads={threads};",
        "SET root_structural_aggregate='off';",
        f"CREATE OR REPLACE TEMP TABLE expected AS {query};",
        "SET root_structural_aggregate='on';",
        f"CREATE OR REPLACE TEMP TABLE actual AS {query};",
        "SELECT EXISTS(SELECT * FROM expected) AND NOT EXISTS(SELECT * FROM expected EXCEPT ALL SELECT * FROM actual) AND NOT EXISTS(SELECT * FROM actual EXCEPT ALL SELECT * FROM expected);",
        f"EXPLAIN {query};",
    ])


keys = ["event_fk", "vecLayer_idx", "groups_idx", "hits_idx", "refs_idx"]
for mode, threads in itertools.product(("object", "serialized", "auto"), (1, 4)):
    source = scan("index_aggregate_depth", deep_path, mode)
    for depth in range(1, len(keys) + 1):
        group = ",".join(keys[:depth])
        case(f"depth_{depth}_{mode}_{threads}",
             f"SELECT {group},count(*) n,sum(value::HUGEINT) s,bit_or(value::UBIGINT) m FROM {source} GROUP BY {group}", threads)
    group = ",".join(reversed(keys))
    case(f"reversed_filtered_{mode}_{threads}",
         f"SELECT {group},count(*) FILTER(WHERE value>2) n,sum(CASE WHEN value%2=0 THEN value END) s FROM {source} WHERE value>1 GROUP BY {group} HAVING count(*)>0", threads)

source = scan("index_aggregate_depth", deep_path, "object")
group = "event_fk,vecLayer_idx,groups_idx"
aggregates = {
    "count": "count(*)",
    "count_nullable": "count(CASE WHEN value%2=0 THEN value END)",
    "sum": "sum(value::HUGEINT)",
    "avg": "avg(value::DOUBLE)",
    "min": "min(value)",
    "max": "max(value)",
    "bit_or": "bit_or(value::UBIGINT)",
    "bit_and": "bit_and(value::UBIGINT)",
    "bit_xor": "bit_xor(value::UBIGINT)",
    "variance": "round(var_pop(value::DOUBLE),10)",
    "stddev": "round(stddev_pop(value::DOUBLE),10)",
    "covariance": "round(covar_pop(value::DOUBLE,refs_idx::DOUBLE),10)",
    "correlation": "round(corr(value::DOUBLE,refs_idx::DOUBLE),10)",
    "null_filter": "sum(value::HUGEINT) FILTER(WHERE value<0)",
}
for name, expression in aggregates.items():
    case(name, f"SELECT {group},{expression} AS result FROM {source} GROUP BY {group}")
payload = ",".join(f"{expression} AS a{i}" for i, expression in enumerate(aggregates.values()))
case("all_fixed_state_functions", f"SELECT {group},{payload} FROM {source} GROUP BY {group}")
case("aliases", f"SELECT e,g,count(*) n FROM (SELECT event_fk e,vecLayer_idx g,value FROM {source}) t GROUP BY g,e")
for name, group in (("missing_event", "vecLayer_idx"), ("missing_parent", "event_fk,groups_idx"),
                    ("computed_group", "event_fk,value%2")):
    case(name, f"SELECT {group},count(*) FROM {source} GROUP BY {group}", optimized=False)

for name, expression in (("distinct", "count(DISTINCT value)"), ("list", "list(value ORDER BY refs_idx)"),
                         ("median", "median(value)"), ("string_agg", "string_agg(value::VARCHAR,',' ORDER BY refs_idx)"),
                         ("mixed_distinct", "count(*),count(DISTINCT value) FILTER(WHERE value>2)")):
    case(name, f"SELECT event_fk,vecLayer_idx,groups_idx,hits_idx,{expression} FROM {source} GROUP BY ALL", optimized=False)

cursor = scan("index_cursor", "/TestEvent/vecHit/weights/value", "object")
for threads in (1, 4):
    for depth, group in enumerate(("event_fk", "event_fk,vecHit_idx", "event_fk,vecHit_idx,weights_idx"), 1):
        case(f"cursor_{depth}_{threads}",
             f"SELECT {group},count(*) n,sum(value::HUGEINT) s,count(*) FILTER(WHERE value>4090) high FROM {cursor} GROUP BY {group}", threads)
    hits = scan("index", "/TestEvent/vecHit/u", "serialized")
    wires = scan("index", "/TestEvent/vecHit/compressed", "serialized")
    for name, group in (("same_side", "h.event_fk,h.vecHit_idx"), ("mixed_side", "w.vecHit_idx,h.event_fk")):
        case(f"join_{name}_{threads}",
             f"SELECT {group},count(*) n,sum(h.vecHit_idx::HUGEINT) s,min(w.value) lo,max(h.value) hi FROM {hits} h JOIN {wires} w USING(event_fk,vecHit_idx) GROUP BY {group}", threads)

result = subprocess.run(command, input="\n".join(sql), text=True, capture_output=True)
if result.returncode:
    raise RuntimeError(f"DuckDB exited with {result.returncode}\n{result.stderr}\n{result.stdout[-4096:]}")
blocks = re.split(r"(?m)^CASE:([^\n]+)\n", result.stdout)
if blocks[0].strip() != "true" or len(blocks) != 1 + 2 * len(cases):
    raise RuntimeError(result.stdout)
for i, (name, optimized) in enumerate(cases):
    actual_name, block = blocks[2 * i + 1:2 * i + 3]
    selected = bool(re.search(r"ROOT_STRUCTURAL_AGGREGATE|Root Structural Aggregate", block, re.I))
    if name != actual_name or not block.splitlines() or block.splitlines()[0] != "true" or selected != optimized:
        raise AssertionError(f"{name}: optimized={optimized}, selected={selected}\n{block}")
    print(f"[OK] structural aggregate {name}", file=sys.stderr)
