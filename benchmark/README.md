# ROOT4DuckDB Google Benchmarks

The benchmark layer is opt-in and does not change ordinary extension/community builds.

## Build

```bash
cmake -S duckdb -B build/release \
  -DROOT4DUCKDB_BUILD_BENCHMARKS=ON \
  -DROOT4DUCKDB_BUILD_BENCHMARK_FIXTURES=ON
cmake --build build/release --target \
  root_microbench root_reader_benchmark \
  root_bench_fixture_generator root_bench_compass_object_generator -j4
```

Two Google Benchmark binaries are produced under `build/release/extension/root`:

- `root_microbench` — isolated hot-path measurements such as selection-span traversal and ROOT block decompression;
- `root_reader_benchmark` — in-process DuckDB/ROOT4DuckDB reader benchmarks over real `@file` lists or generated ROOT fixtures.

The reader benchmark opens one in-memory DuckDB instance, loads the same `root.duckdb_extension` artifact used by normal DuckDB, and keeps process/extension startup outside timed iterations. Each measured case still includes SQL bind/plan/execution and full result materialization.

## Checks

DuckDB's top-level CMake build does not use CTest for extension tests, so benchmark regression checks are exposed as explicit build targets:

```bash
cmake --build build/release --target root_benchmark_checks -j4
```

Focused checks are also available:

```bash
cmake --build build/release --target root_reader_benchmark_no_autoinstall_check
cmake --build build/release --target root_reader_benchmark_smoke_check
cmake --build build/release --target root_microbench_smoke_check
```

The no-autoinstall check runs with an unusable HOME path. It fails if the benchmark host tries to install DuckDB extensions into the user's home directory.

## Real ROOT files

For performance conclusions, use genuine experiment files instead of generated fixtures. Put one ROOT path per line into a normal `@file` list:

```text
/eos/experiment/compass/data/2022/W02/slot1/mDST/file1.root
/eos/experiment/compass/data/2022/W02/slot1/mDST/file2.root
```

Then run the same logical scan through `auto`, `serialized`, and `object`:

```bash
/usr/bin/time -v build/release/extension/root/root_reader_benchmark \
  --root4duckdb-files=/tmp/root-files.txt \
  --root4duckdb-dictionary=/path/to/libPhast.so \
  --root4duckdb-path=/PaEvent/vecTrack \
  --root4duckdb-column=chi2tot \
  --root4duckdb-label=COMPASS_W02 \
  --root4duckdb-threads=1,4,14 \
  --benchmark_repetitions=3 \
  --benchmark_report_aggregates_only=true
```

This mode does not generate, copy or rewrite ROOT files. The list is passed directly to `read_root('@file', ...)`. Before timed iterations the benchmark runs `EXPLAIN` and `EXPLAIN ANALYZE`, checks that forced `serialized` and `object` cases actually used the requested decoding route, and verifies identical `count,sum` results across all reader modes and thread counts.

The repository also contains a compact launcher:

```bash
bash scripts/benchmark-real-root.sh /tmp/root-files.txt /path/to/libPhast.so /PaEvent/vecTrack chi2tot 1,4,14 3
```

The report includes `InputFiles`, `PhysicalReadGiB`, `SerializedEntries`, `ObjectEntries`, `ValidationEntries`, `ExactBindings`, `AncestorBindings`, `ProxyBindings`, `ObjectBindings`, `SerializedBasketMiB`, and `SerializedEntryMiB`. This makes a timing comparison invalid if the two cases did materially different physical work and makes the actual ROOT physical layout visible instead of inferred.

For COMPASS performance across increasing semantic depth, use the built-in real-data suite:

```bash
/usr/bin/time -v build/release/extension/root/root_reader_benchmark \
  --root4duckdb-files=/tmp/w08-20-files.txt \
  --root4duckdb-dictionary=/path/to/libPhast.so \
  --root4duckdb-suite=compass-depth \
  --root4duckdb-label=COMPASS_W08_20files \
  --root4duckdb-threads=1,4,14 \
  --benchmark_repetitions=3 \
  --benchmark_report_aggregates_only=true
```

The suite registers the same `auto`, `serialized`, and `object` comparison for:

- `L1_TrackScalar_chi2tot`: `/PaEvent/vecTrack/chi2tot`;
- `L1_TrackFixed13_expected`: `/PaEvent/vecTrack/expected`;
- `L2_TParFixed6_Par`: `/PaEvent/vecTrack/vecTPar/Par`;
- `L2_TParFixed15_Cov`: `/PaEvent/vecTrack/vecTPar/Cov`;
- `L2_TrackVector_vecRich`: `/PaEvent/vecTrack/vecRich/value`.

The ordinary benchmark run also compares the warm-up aggregate across reader modes and thread counts inside each logical workload, so a timing result is rejected if `count,sum` changes. `ExactBindings` versus `AncestorBindings` shows whether a workload used a directly split physical branch or decoded through a persistent ancestor branch.

Environment equivalents are available for the main external-input arguments:

- `ROOT4DUCKDB_BENCH_FILES`
- `ROOT4DUCKDB_BENCH_PATH`
- `ROOT4DUCKDB_BENCH_COLUMN`
- `ROOT4DUCKDB_BENCH_SUITE`
- `ROOT4DUCKDB_BENCH_DICTIONARY`
- `ROOT4DUCKDB_BENCH_THREADS`

## Synthetic layouts

`root_bench_fixture_generator` creates physical layouts:

- COMPASS-like `PaEvent` with split `TClonesArray<R4DPhysicalTrack>` leaves such as `vecTrack.chi2tot`, `vecTrack.id`, `vecTrack.Cov`;
- SPD-like `spdsim` with `MCEvent.`, `MCTracks`, `MCParticles`, `MCVertices`.

`root_bench_compass_object_generator` creates:

```text
R4DCompassEvent
└── vecTrack[]
    ├── chi2tot
    └── vecTPar[]
        ├── Par[5]
        └── Cov[15]
```

Both generators are deterministic and refuse to overwrite existing ROOT files.

## Standard dataset

The reader suite expects scenario directories below one data root:

```text
DATA/
├── compass_object_mixed/
├── compass_object_small/
├── compass_object_large/
├── compass_object_dense/
├── compass_many_files/
├── spd_many_files/
└── spd_dense/
```

The standard fixture used during development is:

- mixed: 4 files × 20,000 events, tracks 8–48, basket switch at entry 8190;
- small: 2 × 20,000, tracks 8–48, small baskets throughout;
- large: 2 × 20,000, tracks 8–48, 25,600,000-byte baskets from entry 0;
- dense object: 2 × 10,000, tracks 96–160, five TPar states;
- physical COMPASS many-files: 32 × 4,000, 32 tracks/event;
- SPD many-files: 32 × 4,000, 32 tracks/event;
- SPD dense: 4 × 12,000, 128 tracks/event.

Existing generated data can be reused directly; generation is not part of benchmark timing.

## Validate before a heavy run

Every benchmark case performs `EXPLAIN` and one warm-up query outside timed iterations. For an explicit correctness/preflight pass over all requested variants:

```bash
build/release/extension/root/root_reader_benchmark \
  --root4duckdb-data=/eos/experiment/compass/scratch/SSS/root4duckdb-benchmark/standard-001 \
  --root4duckdb-threads=4 \
  --root4duckdb-validate-only
```

Validation compares `count,sum` results across reader modes and thread configurations belonging to the same logical case. A mismatch exits non-zero.

## Run

```bash
/usr/bin/time -v build/release/extension/root/root_reader_benchmark \
  --root4duckdb-data=/eos/experiment/compass/scratch/SSS/root4duckdb-benchmark/standard-001 \
  --root4duckdb-threads=1,4,14 \
  --benchmark_repetitions=3 \
  --benchmark_report_aggregates_only=true
```

The suite registers:

- `auto`, `serialized`, and `object` readers for every dictionary-backed COMPASS scenario;
- full scans at each requested DuckDB thread count;
- explicit `chi2tot < 5.2` and SPD `fPx < 0.01` filters;
- explicit `Cov_idx IN (0,3,5)` serialized selection;
- physical COMPASS many-file scans;
- SPD many-file and high-multiplicity scans.

Use normal Google Benchmark filtering for focused runs:

```bash
build/release/extension/root/root_reader_benchmark \
  --root4duckdb-data=/eos/experiment/compass/scratch/SSS/root4duckdb-benchmark/standard-001 \
  --root4duckdb-threads=1,4,14 \
  --benchmark_filter='ROOTReader/COMPASS_Object_Mixed/Full/.*' \
  --benchmark_repetitions=5
```

Custom options may also be supplied through:

- `ROOT4DUCKDB_BENCH_DATA`;
- `ROOT4DUCKDB_BENCH_EXTENSION`;
- `ROOT4DUCKDB_BENCH_DICTIONARY`;
- `ROOT4DUCKDB_BENCH_THREADS`.

The extension and dictionary default to files next to the benchmark executable.

## Counters and interpretation

Full scans report processed rows through Google Benchmark's item-rate counter. `Chi2Lt5p2`, `PxLt0p01`, and `CovIdx_0_3_5` report `SelectedRows` instead of presenting post-filter rows as scan throughput. Every case also reports `Rows`, `DatasetGiB`, and `DuckDBThreads`.

These fixtures are controlled synthetic layouts, not binary-identical PHAST or SpdRoot files. They are regression and mechanism tests. Performance conclusions about COMPASS or SPD must use the real-file mode above.
