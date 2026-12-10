<div align="center">

<img src="assets/images/Root4duckdb Winter Analytics Banner.png" alt="ROOT to SQL" width="100%">

<p>
  <a href="https://github.com/LordVitiate/root4duckdb/releases/latest">
    <img alt="Latest release" src="https://img.shields.io/github/v/release/LordVitiate/root4duckdb?sort=semver&style=flat">
  </a>
  <a href="https://deepwiki.com/LordVitiate/root4duckdb/">
    <img alt="Ask DeepWiki" src="https://img.shields.io/badge/Ask-DeepWiki-brightgreen">
  </a>
  <a href="https://duckdb.org/community_extensions/extensions/root">
    <img alt="DuckDB Community Extension" src="https://img.shields.io/badge/DuckDB%20Community-root-B255FF">
  </a>
  <img alt="DuckDB" src="https://img.shields.io/badge/DuckDB-Cyanoptera%202.0.0-FFF000">
  <img alt="CERN ROOT" src="https://img.shields.io/badge/CERN%20ROOT-6.40-2c6aa6">
  <img alt="Platform" src="https://img.shields.io/badge/platform-Linux%20x86__64-lightgrey">
  <img alt="License" src="https://img.shields.io/badge/license-MIT-orange">
</p>

</div>

## Latest news ❄️
- **2026-12-10 — ROOT4DuckDB v3.12.0 released.** Our next development priorities are **extension stability, comprehensive validation and benchmarking**, further development of graph-inspired query optimizations, RNTuple support, and seamless access to CERN Open Data.
- **2026-11-03 — One TRILLION indexed ROOT values!** ROOT4DuckDB indexed **1.08 trillion values** across **1,396 ROOT files with real experimental data** (5.14 TB) on a single node (16 vCPU, 30 GB RAM) in approximately 95 minutes, averaging **189 million indexed values/s**. The resulting Apache Iceberg metadata index occupies just 138 MiB. 🏆 **The 2026 Ig-Nobel-eynik Prize for outstanding achievements in unfounded skepticism** has officially been awarded to its one and only nominee. Congratulations to the laureate!
- **2026-11-02** — 🎉 We [joined](https://duckdb.org/community_extensions/extensions/root) the community!
- **2026-10-27 — DuckDB 2.0 migration.** The development branch builds against DuckDB 2.0.0 (Cyanoptera).
- **2026-10-09 — Fixes driven by real analysis.** Production ROOT data exposed schema-evolution and projection issues; fixes were checked against the object reader. EOS/FUSE cache range pruning and physical I/O diagnostics were also improved.
- **2026-10-09 — DuckDB 1.5.6 migration.** The development source tree and build scripts now target DuckDB 1.5.6; published release binaries retain their own version requirements.
- **2026-08-25 — Relation-level ROOT queries and parallel decoding.** `read_root()` now selects objects and collections as SQL relations, exposes their immediate fields as columns. Both object and serialized readers now parallelize single-file scans, while multi-column serialized reads share basket decoding work across sibling fields. Exact remote [ROOT URIs](https://root.cern/doc/master/classTS3WebFile.html), including `s3://` and `davix://`, use the common ROOT input layer.
- **2026-08-13 — ROOT histograms in SQL.** `TH1`, `TH2`, `TH3` and profile objects are available as relational views.
- **2026-08-11 — 10.7 billion values on one node.** A direct query scanned 117 remote ROOT files in 10 min 44 s at 16.6 million values/s with approximately 1.3 GiB peak memory. [Methodology and results](https://github.com/LordVitiate/root4duckdb/blob/main/docs/direct-multifile-scan.md).

## Quick start

<img src="./assets/images/root4duckdb-demo.gif" alt="ROOT4DuckDB Demo" width="600"/>

### Install from DuckDB Community Extensions

```sql
INSTALL root FROM community;
LOAD root;
```

See the [compatibility matrix](https://duckdb.org/community_extensions/extensions/root#compatibility-matrix) for available builds. Community Extensions may provide an earlier version than the latest GitHub release.

### Manual installation

The current binary release requires:

- DuckDB **2.0.0**;
- Linux x86-64;
- a compatible CERN ROOT installation and C++ runtime.

Available builds:

| Platform | ROOT version | Download |
|---|---|---|
| CERN EL9 | 6.40.04 | [Extension](https://github.com/LordVitiate/root4duckdb/releases/download/v3.12.0/root4duckdb-v3.12.0-capi-v2.0.0-el9-x86_64.duckdb_extension) |
| Ubuntu 24.04 | 6.36.14 (Snap) | [Extension](https://github.com/LordVitiate/root4duckdb/releases/download/v3.12.0/root4duckdb-v3.12.0-capi-v2.0.0-linux_amd64-root-6.36.14.duckdb_extension) |

Download the appropriate extension and rename it to `root.duckdb_extension`.

The standalone extension is not signed with an official DuckDB key. Start DuckDB with:

```bash
duckdb -unsigned
```

Load the extension:

```sql
LOAD './root.duckdb_extension';
```

### Read ROOT data

Inspect a ROOT file:

```sql
SELECT *
FROM read_root('events.root');
```

Inspect the structure of a ROOT tree:

```sql
SELECT *
FROM root_describe('events.root', '/Events');
```

Read a primitive branch from a TTree:

```sql
SELECT energy
FROM read_root('events.root', path_prefix := '/Events');
```

Read a nested C++ object using its ROOT dictionary:

```sql
SELECT *
FROM read_root(
    'events.root',
    dictionary := 'libEvent.so',
    path_prefix := '/Event/tracks/momentum'
);
```

The `path_prefix` parameter identifies the object or collection to read inside the ROOT file.

Query a ROOT histogram:

```sql
SELECT x_low, x_high, content, error
FROM read_root('analysis.root', path_prefix := '/analysis/mass');
```

## Why root4duckdb?

ROOT efficiently stores complex scientific data. But an experiment is usually a dataset distributed across thousands of files, branches and baskets.

ROOT4DuckDB provides one logical SQL layer over that storage:

- one logical path across different ROOT layouts;
- automatic selection of the safest efficient reader;
- selective file, basket and entry reads;
- reusable statistics, Bloom filters and snapshots;
- direct integration with DuckDB queries, joins and aggregates;
- no conversion of the original event data.

**ROOT stores the data. ROOT4DuckDB makes it a queryable data platform.**

## Features

- primitive and deeply nested ROOT fields;
- fully split, partially split and unsplit layouts;
- one serialized-first path reader with verified deep-layout decoding and an object compatibility backend;
- automatic correctness fallback;
- local, remote and parallel multi-file scans;
- projection and predicate pushdown;
- basket-aware indexes with statistics and Bloom filters;
- versioned metadata through Apache Iceberg;
- relational views for ROOT histograms.

Nested collections become ordinary rows:

```text
/Event/tracks/hits/energy

event_id | tracks_idx | hits_idx | energy
```

ROOT4DuckDB hides the physical traversal while preserving the logical structure through index columns.

## Performance

ROOT4DuckDB indexed over **one trillion values** from a large-scale scientific dataset on a single computing node.

| Metric | Result |
|---|---:|
| ROOT files indexed | 1,396 |
| Original data size | 5.14 TB |
| Events | 1,337,375,629 |
| Indexed logical paths | 9 |
| Indexed values | **1,080,494,681,830** |
| Indexing time | 1 h 35 min |
| Average indexing rate | **189 million values/s** |
| Computing resources | 16 vCPU, 30 GB RAM |
| Peak memory | approximately 2.75 GiB |
| Apache Iceberg index size | **138 MiB** |

The original ROOT files remain unchanged. Only metadata is stored in Apache Iceberg, enabling selective access, reusable statistics and structure-aware SQL queries.

The published index covers 1,396 of the 1,400 input files; four unavailable sources were excluded during recovery. Successful queries against the recovered index were subsequently verified.

These are measured results from a real scientific workload, not universal performance claims.

## Release files

For normal use, download:

```text
root.duckdb_extension
```

The release archive additionally contains licenses, checksums and build information for auditing and redistribution.

Apache Iceberg and the compiler runtime are embedded in the extension. Separate Iceberg or GCC runtime libraries are not required.

ROOT remains external because its I/O runtime and experiment dictionaries must match the environment that opens the data.

## Building

```bash
./build-iceberg.sh --clean --jobs $(nproc)
./build-root4duckdb.sh --clean --package --jobs $(nproc)
```

Release artifacts are written to `dist/`.

The build requires a C++23 compiler, CMake 3.25+, Python, Ninja and CERN ROOT.

See [Building from source](docs/building-from-source.md).

## Documentation

- [How ROOT4DuckDB reads a ROOT file](docs/root-reading-pipeline.md)
- [SQL reference](docs/sql-interface.md)
- [Building from source](docs/building-from-source.md)
- [Performance and validation](docs/direct-multifile-scan.md)

Generate the C++ API documentation with:

```bash
doxygen Doxyfile
```

## Status

ROOT4DuckDB is an actively developed scientific data access and analytics platform, already used in large-scale scientific data analysis.

Development focuses on correctness, stability, performance, reproducibility and compatibility with existing scientific software and data formats.


## SAST Tools

[PVS-Studio](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source) - static code analyzer for Enterprise (C, C++, C#, Go, and Java) and Web (JS and TS) development.

## License

ROOT4DuckDB is distributed under the [MIT License](LICENSE).

Developed by **Seraphim S.**  
[sserubin@jinr.ru](mailto:sserubin@jinr.ru)
