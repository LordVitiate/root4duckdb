from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FixtureRuntimeValidationTests(unittest.TestCase):
    def test_dependency_check_consumes_full_ldd_output_and_reports_errors(self) -> None:
        script = (ROOT / "scripts/run-integration-test.sh").read_text()
        start = script.index("validate_fixture_runtime() {")
        end = script.index("\n}\n", start) + 3
        with tempfile.TemporaryDirectory() as directory:
            for library in ("libCore.so", "libRIO.so", "libTree.so"):
                (Path(directory) / library).touch()
            shell = r'''
set -euo pipefail
ROOT_LIBDIR="$1"
mode="$2"
ldd() {
    if [[ "$mode" == failed ]]; then
        echo "simulated ldd error" >&2
        return 1
    fi
    for library in libCore.so libRIO.so libTree.so; do
        if [[ "$mode" == missing && "$library" == libTree.so ]]; then
            printf '%s => not found\n' "$library"
        else
            printf '%s => %s/%s (0x1234)\n' "$library" "$ROOT_LIBDIR" "$library"
        fi
    done
    for ((i=0; i<4096; ++i)); do
        printf 'libOther.so => /some/long/dependency/path/libOther.so (0x1234567890)\n'
    done
}
''' + script[start:end] + "\nvalidate_fixture_runtime fake-executable\n"
            for mode, status, message in (
                ("valid", 0, ""),
                ("missing", 2, "ROOT runtime mismatch"),
                ("failed", 2, "simulated ldd error"),
            ):
                with self.subTest(mode=mode):
                    result = subprocess.run(
                        ["bash", "-c", shell, "bash", directory, mode],
                        capture_output=True, text=True, timeout=10,
                    )
                    self.assertEqual(result.returncode, status, result.stderr)
                    self.assertIn(message, result.stderr)


if __name__ == "__main__":
    unittest.main()
