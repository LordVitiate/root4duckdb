import sqlite3
import sys
import unittest
from collections import Counter
from pathlib import Path
from urllib.parse import unquote, urlparse

import pyarrow as pa
import pyarrow.parquet as pq
from pyiceberg.table import StaticTable

CATALOG = Path(sys.argv.pop(1))
TABLE_NAMES = {"files", "schemas", "access", "baskets", "path_sources", "snapshots", "commits", "generation_sources"}
ARROW_TYPES = {"long": pa.int64(), "string": pa.string(), "binary": pa.binary(),
               "double": pa.float64(), "boolean": pa.bool_()}


def local_path(uri):
    parsed = urlparse(uri)
    if parsed.scheme not in ("", "file"):
        raise ValueError(f"Not a local test URI: {uri}")
    return Path(unquote(parsed.path))


def rows(arrow_table):
    return Counter(repr(tuple(row.items())) for row in arrow_table.to_pylist())


class IcebergV2Interop(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        database = CATALOG / "catalog.sqlite"
        if not database.is_file():
            raise AssertionError(f"Missing Iceberg fixture catalog: {database}")
        with sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True) as connection:
            locations = dict(connection.execute(
                "SELECT table_name, metadata_location FROM iceberg_tables WHERE table_namespace = 'root_index'"))
        if set(locations) != TABLE_NAMES:
            raise AssertionError(f"Unexpected catalog tables: {set(locations)}")
        cls.tables = {name: StaticTable.from_metadata(location) for name, location in locations.items()}

    def test_format_version(self):
        for name, table in self.tables.items():
            with self.subTest(table=name):
                self.assertEqual(table.metadata.format_version, 2)

    def test_parquet_field_ids(self):
        for name, table in self.tables.items():
            expected = {field.name: field.field_id for field in table.schema().fields}
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    schema = pq.ParquetFile(local_path(task.file.file_path)).schema_arrow
                    actual = {field.name: int(field.metadata[b"PARQUET:field_id"]) for field in schema}
                    self.assertEqual(actual, expected)

    def test_parquet_physical_types(self):
        for name, table in self.tables.items():
            expected = {field.name: ARROW_TYPES[str(field.field_type)] for field in table.schema().fields}
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    schema = pq.ParquetFile(local_path(task.file.file_path)).schema_arrow
                    self.assertEqual({field.name: field.type for field in schema}, expected)

    def test_snapshot_history(self):
        for name, table in self.tables.items():
            with self.subTest(table=name):
                history = sorted(table.metadata.snapshots, key=lambda snapshot: snapshot.sequence_number)
                self.assertEqual(len(history), 2)
                self.assertEqual(history[1].parent_snapshot_id, history[0].snapshot_id)
                self.assertGreater(history[1].sequence_number, history[0].sequence_number)
                self.assertEqual(table.current_snapshot().snapshot_id, history[1].snapshot_id)

    def test_generation_summary(self):
        for name, table in self.tables.items():
            with self.subTest(table=name):
                generations = [snapshot.summary.additional_properties["root4duckdb.generation-id"]
                               for snapshot in table.metadata.snapshots]
                self.assertEqual(len(set(generations)), 2)

    def test_generation_retention_tags(self):
        for name, table in self.tables.items():
            for snapshot in table.metadata.snapshots:
                with self.subTest(table=name, snapshot=snapshot.snapshot_id):
                    generation = snapshot.summary.additional_properties["root4duckdb.generation-id"]
                    ref = table.metadata.refs["root4duckdb-generation-" + generation]
                    self.assertEqual(ref.snapshot_id, snapshot.snapshot_id)
                    self.assertEqual(ref.snapshot_ref_type.value, "tag")
                    self.assertEqual(ref.max_ref_age_ms, 2**63 - 1)

    def test_partition_spec(self):
        for name, table in self.tables.items():
            with self.subTest(table=name):
                fields = table.spec().fields
                if name in {"files", "baskets", "generation_sources"}:
                    self.assertEqual(len(fields), 1)
                    self.assertEqual(fields[0].source_id, table.schema().find_field("column_id").field_id)
                    self.assertEqual(str(fields[0].transform), "identity")
                else:
                    self.assertEqual(len(fields), 0)

    def test_partition_values(self):
        for name in ("files", "baskets", "generation_sources"):
            table = self.tables[name]
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    data = pq.ParquetFile(local_path(task.file.file_path)).read(columns=["column_id"])
                    self.assertEqual(set(data.column("column_id").to_pylist()), {task.file.partition[0]})

    def test_partition_pruning(self):
        from pyiceberg.expressions import EqualTo
        for name in ("files", "baskets", "generation_sources"):
            table = self.tables[name]
            all_files = list(table.scan().plan_files())
            values = {task.file.partition[0] for task in all_files}
            self.assertGreaterEqual(len(values), 2)
            for value in values:
                with self.subTest(table=name, column_id=value):
                    scan = table.scan(row_filter=EqualTo("column_id", value))
                    tasks = list(scan.plan_files())
                    self.assertLess(len(tasks), len(all_files))
                    self.assertTrue(all(task.file.partition[0] == value for task in tasks))
                    expected = [row for row in table.scan().to_arrow().to_pylist() if row["column_id"] == value]
                    self.assertEqual(rows(scan.to_arrow()), rows(pa.Table.from_pylist(expected)))

    def test_manifest_lists(self):
        for name, table in self.tables.items():
            for snapshot in table.metadata.snapshots:
                with self.subTest(table=name, snapshot=snapshot.snapshot_id):
                    self.assertTrue(local_path(snapshot.manifest_list).is_file())
                    manifests = snapshot.manifests(table.io)
                    self.assertTrue(manifests)
                    for manifest in manifests:
                        self.assertEqual(local_path(manifest.manifest_path).stat().st_size, manifest.manifest_length)
                        self.assertLessEqual(manifest.sequence_number, snapshot.sequence_number)

    def test_manifest_data_files(self):
        for name, table in self.tables.items():
            for snapshot in table.metadata.snapshots:
                with self.subTest(table=name, snapshot=snapshot.snapshot_id):
                    tasks = list(table.scan(snapshot_id=snapshot.snapshot_id).plan_files())
                    self.assertTrue(tasks)
                    paths = [task.file.file_path for task in tasks]
                    self.assertEqual(len(set(paths)), len(paths))
                    for task in tasks:
                        path = local_path(task.file.file_path)
                        self.assertEqual(path.stat().st_size, task.file.file_size_in_bytes)
                        self.assertEqual(pq.ParquetFile(path).metadata.num_rows, task.file.record_count)
                        self.assertFalse(task.delete_files)

    def test_file_value_counts(self):
        for name, table in self.tables.items():
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    footer = pq.ParquetFile(local_path(task.file.file_path)).metadata
                    for i, field in enumerate(table.schema().fields):
                        if footer.num_row_groups:
                            self.assertEqual(task.file.value_counts[field.field_id],
                                             sum(footer.row_group(j).column(i).num_values
                                                 for j in range(footer.num_row_groups)))

    def test_file_column_sizes(self):
        for name, table in self.tables.items():
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    footer = pq.ParquetFile(local_path(task.file.file_path)).metadata
                    for i, field in enumerate(table.schema().fields):
                        if footer.num_row_groups:
                            self.assertEqual(task.file.column_sizes[field.field_id],
                                             sum(footer.row_group(j).column(i).total_compressed_size
                                                 for j in range(footer.num_row_groups)))

    def test_file_null_counts(self):
        for name, table in self.tables.items():
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    data = pq.ParquetFile(local_path(task.file.file_path)).read()
                    for field in table.schema().fields:
                        if field.field_id in task.file.null_value_counts:
                            self.assertEqual(task.file.null_value_counts[field.field_id],
                                             data.column(field.name).null_count)

    def test_identity_partition_bounds(self):
        for name in ("files", "baskets", "generation_sources"):
            table = self.tables[name]
            field_id = table.schema().find_field("column_id").field_id
            for task in table.scan().plan_files():
                with self.subTest(table=name, file=task.file.file_path):
                    if task.file.record_count and task.file.partition[0] is not None:
                        expected = task.file.partition[0].encode("utf-8")
                        self.assertEqual(task.file.lower_bounds[field_id], expected)
                        self.assertEqual(task.file.upper_bounds[field_id], expected)

    def test_independent_values(self):
        for name, table in self.tables.items():
            for snapshot in table.metadata.snapshots:
                with self.subTest(table=name, snapshot=snapshot.snapshot_id):
                    scan = table.scan(snapshot_id=snapshot.snapshot_id)
                    expected = Counter()
                    columns = [field.name for field in table.schema().fields]
                    for task in scan.plan_files():
                        expected.update(rows(pq.ParquetFile(local_path(task.file.file_path)).read(columns=columns)))
                    self.assertEqual(rows(scan.to_arrow().select(columns)), expected)

    def test_root_generation_pins(self):
        commits = self.tables["commits"].scan().to_arrow().to_pylist()
        self.assertEqual(len(commits), 2)
        generations = {row["root_snapshot_id"] for row in commits if row["state"] == "COMMITTED"}
        self.assertEqual(len(generations), 2)
        mappings = self.tables["snapshots"].scan().to_arrow().to_pylist()
        for generation in generations:
            with self.subTest(generation=generation):
                mapping = {row["table_name"]: row for row in mappings if row["root_snapshot_id"] == generation}
                self.assertEqual(set(mapping), TABLE_NAMES - {"commits", "snapshots"})
                for name, row in mapping.items():
                    snapshot_id = row["iceberg_snapshot_id"]
                    pinned = self.tables[name].scan(snapshot_id=snapshot_id)
                    self.assertIsNotNone(self.tables[name].snapshot_by_id(snapshot_id))
                    self.assertGreaterEqual(pinned.to_arrow().num_rows, row["record_count"])
                    self.assertTrue(local_path(row["metadata_location"]).is_file())
                selected = self.tables["files"].scan(snapshot_id=mapping["files"]["iceberg_snapshot_id"]).to_arrow()
                own = [row for row in selected.to_pylist() if row["snapshot_id"] == generation]
                self.assertEqual(len(own), 2)
                self.assertTrue(all(row["total_entries"] == 3 and row["value_count"] == 3 for row in own))


if __name__ == "__main__":
    unittest.main(verbosity=2)
