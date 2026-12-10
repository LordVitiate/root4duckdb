import csv
import io
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

DUCKDB, EXTENSION, FIXTURE, ROOT = [str(pathlib.Path(p).resolve()) for p in sys.argv[1:5]]
sys.argv = sys.argv[:1]
X = "/spdsim/event_x"
TRACK = "/spdsim/MCTracks/fUniqueID"


def q(value):
    return "'" + str(value).replace("'", "''") + "'"


class RefreshTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="root4duckdb-refresh-")
        self.addCleanup(self.temp.cleanup)
        self.base = pathlib.Path(self.temp.name)
        self.a, self.b, self.c = [self.base / (name + ".root") for name in ("a", "b", "c")]
        for source in (self.a, self.b):
            shutil.copyfile(FIXTURE, source)
        self.catalog = self.base / "index"
        self.initial = self.build([self.a, self.b])[0][1]

    def query(self, sql):
        result = subprocess.run([DUCKDB, "-unsigned", "-bail", "-csv", "-noheader", ":memory:", "-c",
                                 f"LOAD {q(EXTENSION)}; {sql}"], capture_output=True, text=True, check=True)
        return list(csv.reader(io.StringIO(result.stdout)))

    def build(self, files, mode=None, paths=X, options=""):
        inventory = q(json.dumps([str(p) for p in files]))
        update = "" if mode is None else f",update_mode:={q(mode)}"
        return self.query(f"SELECT status,snapshot_id,message FROM root_build_index({inventory},'spdsim',{q(paths)},"
                          f"{q(self.catalog)},reader_mode:='serialized',index_threads:=1{update}{options})")

    def members(self, generation):
        return self.query(f"SELECT root_uri,logical_path,physical_snapshot_id,event_base,total_entries FROM "
                          f"root_iceberg_metadata_scan({q(self.catalog)},'generation_sources',0,[]::VARCHAR[],[]::VARCHAR[]) "
                          f"WHERE snapshot_id={q(generation)} ORDER BY root_uri,logical_path")

    def count(self):
        return self.query(f"SELECT count(*) FROM root_iceberg_metadata_scan({q(self.catalog)},'commits',0,"
                          "[]::VARCHAR[],[]::VARCHAR[])")[0][0]

    def read(self):
        return self.query(f"SELECT event_fk,value::BIGINT FROM read_root_dataset({q(self.catalog)},{q(X)},"
                          "reader_mode:='serialized') ORDER BY event_fk")

    def test_metadata_scan_binding_and_projection(self):
        relation = (f"root_iceberg_metadata_scan({q(self.catalog)},'commits',0,"
                    "[]::VARCHAR[],[]::VARCHAR[])")
        self.assertEqual(self.query(f"SELECT root_snapshot_id FROM {relation}"), [[self.initial]])
        self.assertEqual(self.query(f"SELECT state,root_snapshot_id FROM {relation}"),
                         [["COMMITTED", self.initial]])
        self.assertEqual(self.query(f"SELECT count(*) FROM {relation}"), [["1"]])

    def test_existing_catalog_requires_explicit_mode(self):
        before = self.read()
        members = self.members(self.initial)
        for paths, options in ((X, ""), (TRACK, ""), (TRACK, ",resume:=true"), (TRACK, ",dry_run:=true")):
            with self.assertRaises(subprocess.CalledProcessError) as error:
                self.build([self.a, self.b], paths=paths, options=options)
            self.assertIn("Existing ROOT index requires explicit update_mode", error.exception.stderr)
            self.assertEqual(self.count(), "1")
            self.assertEqual(self.members(self.initial), members)
            self.assertEqual(self.read(), before)
        generation = self.build([self.a, self.b], "replace", TRACK)[0][1]
        self.assertNotEqual(generation, self.initial)
        self.assertEqual({r[1] for r in self.members(generation)}, {TRACK})
        self.assertEqual(self.members(self.initial), members)

    def test_unchanged_generation(self):
        rows = self.build([self.a, self.b], "refresh")
        self.assertEqual({r[1] for r in rows}, {self.initial})
        self.assertTrue(all("reused" in r[2] for r in rows))
        self.assertEqual(self.count(), "1")

    def test_add(self):
        shutil.copyfile(FIXTURE, self.c)
        generation = self.build([self.a, self.b, self.c], "refresh")[0][1]
        rows = self.members(generation)
        self.assertEqual([r[2] for r in rows], [self.initial, self.initial, generation])
        self.assertEqual([r[3] for r in rows], ["0", "3", "6"])
        self.assertEqual(len(self.read()), 9)

    def test_replace_changes_offsets(self):
        subprocess.run([ROOT, "-l", "-b", "-q", f'test/fixtures/make_physical.C("{self.a}",1)'],
                       check=True, capture_output=True, text=True)
        generation = self.build([self.a, self.b], "refresh")[0][1]
        rows = self.members(generation)
        self.assertEqual([r[2] for r in rows], [generation, self.initial])
        self.assertEqual([r[3:] for r in rows], [["0", "4"], ["4", "3"]])
        self.assertEqual(self.read(), [[str(i), str(v)] for i, v in enumerate([7,8,9,10,7,8,9])])
        self.assertEqual(self.members(self.initial)[1][3], "3")

    def test_remove_requires_permission_and_rebases(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.build([self.b], "refresh")
        generation = self.build([self.b], "refresh", options=",allow_source_removal:=true")[0][1]
        self.assertEqual(self.members(generation), [[str(self.b), X, self.initial, "0", "3"]])
        self.assertEqual(self.read(), [["0","7"],["1","8"],["2","9"]])
        self.assertTrue(self.a.is_file())

    def test_extend(self):
        generation = self.build([self.a, self.b], "extend", TRACK)[0][1]
        rows = self.members(generation)
        self.assertEqual(len(rows), 4)
        self.assertTrue(all(r[2] == (self.initial if r[1] == X else generation) for r in rows))
        self.assertEqual(len(self.read()), 6)

    def test_dry_run(self):
        shutil.copyfile(FIXTURE, self.c)
        rows = self.build([self.b, self.c], "refresh", options=",allow_source_removal:=true,dry_run:=true")
        self.assertEqual({r[0] for r in rows}, {"REUSE", "INDEX", "REMOVE"})
        self.assertEqual(self.count(), "1")

    def test_expiration_preserves_committed_generations(self):
        self.build([self.a, self.b], "replace")
        for dry_run in ("true", "false"):
            self.assertEqual(self.query(f"SELECT * FROM root_iceberg_expire_snapshots({q(self.catalog)},"
                                        f"'baskets',4102444800000,1,{dry_run})"), [["0", "false"]])
        self.assertEqual(len(self.members(self.initial)), 2)
        self.assertEqual(len(self.read()), 6)

    def test_catalog_tables(self):
        self.assertEqual(self.query(f"SELECT count(*) FROM root_iceberg_catalog({q(self.catalog)})"), [["8"]])
        self.assertFalse((self.catalog / "current.json").exists())
        self.assertFalse((self.catalog / "_SUCCESS.json").exists())


if __name__ == "__main__":
    unittest.main()
