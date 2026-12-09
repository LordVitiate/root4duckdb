"""Language-level style and syntax checks."""

from __future__ import annotations

import re
import subprocess

from validation.project_validator import ProjectValidator


def check_style(validator: ProjectValidator) -> None:
    """Validate C++ boundaries plus Python and shell syntax."""
    _check_cpp(validator)
    _check_python(validator)
    _check_shell(validator)
    _check_executables(validator)


def _check_cpp(validator: ProjectValidator) -> None:
    """Apply useful JSF-derived header and source hygiene rules."""
    sources = [
        source
        for directory in ("src", "include", "test", "examples")
        for source in (validator.root / directory).rglob("*")
        if source.suffix in (".cpp", ".hpp", ".h", ".C", ".c", ".tpp")
        and not any(part.startswith(".tmp-") for part in source.relative_to(validator.root).parts)
    ]
    for source in sources:
        text = source.read_text()
        relative = source.relative_to(validator.root)
        if re.search(r"\bgSystem\b", text):
            validator.errors.append(f"process-global ROOT gSystem usage: {relative}")
        for line_number, line in enumerate(text.splitlines(), 1):
            if len(line) > 120:
                validator.errors.append(f"C++ line exceeds 120 columns: {relative}:{line_number}")
        if source.suffix == ".hpp":
            if source.is_relative_to(validator.root / "include"):
                header_path = str(source.relative_to(validator.root / "include")).removeprefix("root4duckdb/")
            else:
                header_path = str(relative).replace("test/fixtures/", "test/", 1)
            guard = "ROOT4DUCKDB_" + re.sub(r"[^A-Za-z0-9]", "_", header_path).upper()
            if not text.startswith(f"#ifndef {guard}\n#define {guard}\n") or not text.rstrip().endswith("#endif"):
                validator.errors.append(f"header guard is missing or inconsistent: {relative}")
        if re.search(r"\bstatic\s+inline\b", text):
            validator.errors.append(f"static-inline implementation remains: {relative}")
        if source.suffix == ".hpp" and source.name != "root_iceberg_internal.hpp" and re.search(
            r"\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?\{", text
        ):
            validator.errors.append(f"non-template implementation remains in header: {relative}")
        if re.search(r"^[ \t]*(?:if|for|while)\s*\([^\n]+\)[ \t]*\n(?![ \t]*\{)", text, re.MULTILINE):
            validator.errors.append(f"unbraced control statement remains: {relative}")
        if relative.parts[0] in ("src", "include") and source.name != "root_headers.hpp" and re.search(
            r'^\s*#include\s*[<"](?:Rtypes|T[A-Za-z0-9_]*\.h)', text, re.MULTILINE
        ):
            validator.errors.append(f"ROOT header bypasses root_headers.hpp: {relative}")
        if re.search(r"/(?:home|Users)/", text):
            validator.errors.append(f"machine-specific path: {relative}")
        if re.search(r"^\s*//\s*={4,}", text, re.MULTILINE):
            validator.errors.append(f"decorative separator comment: {relative}")
        if re.search(r"//[^\n]*[А-Яа-яЁё]", text):
            validator.errors.append(f"untranslated source comment: {relative}")


def _check_python(validator: ProjectValidator) -> None:
    """Compile every Python control-plane and test module."""
    scripts = list((validator.root / "scripts").rglob("*.py")) + [
        validator.root / "orchestration/dagster/definitions.py",
        validator.root / "test/production/test_control_plane.py",
    ]
    for script in scripts:
        if not script.is_file():
            continue
        try:
            compile(script.read_text(), str(script), "exec")
        except Exception as exc:  # pragma: no cover - diagnostic path
            validator.errors.append(f"Python syntax failed: {script.relative_to(validator.root)}: {exc}")


def _check_shell(validator: ProjectValidator) -> None:
    """Parse every shell entry point with Bash."""
    scripts = list(validator.root.glob("*.sh")) + list((validator.root / "scripts").rglob("*.sh"))
    for script in scripts:
        # Bash -n accepts a C++-style comment as a command. The codec runner
        # must reject that typo before it can fail under set -e at runtime.
        if script.name == "test-serialized-codec.sh":
            for number, line in enumerate(script.read_text().splitlines(), 1):
                if re.match(r"^\s*//(?:\s|$)", line):
                    validator.errors.append(
                        f"C++-style comment in Bash: {script.relative_to(validator.root)}:{number}"
                    )
        if script.name == "run-integration-test.sh":
            fixtures = set()
            for match in re.finditer(r'^\s*cat > "\$WORK_DIR/([^"\n]+\.sql)"', script.read_text(), re.MULTILINE):
                name = match.group(1)
                if name in fixtures:
                    validator.errors.append(f"duplicate integration SQL fixture: {name}")
                fixtures.add(name)
        try:
            subprocess.run(["bash", "-n", str(script)], check=True, capture_output=True, text=True)
        except subprocess.CalledProcessError as exc:
            message = exc.stderr.strip() or exc.stdout.strip()
            validator.errors.append(f"shell syntax failed: {script.relative_to(validator.root)}: {message}")


def _check_executables(validator: ProjectValidator) -> None:
    """Require executable bits on public command entry points."""
    scripts = (
        "build-iceberg.sh",
        "build-root4duckdb.sh",
        "setup-source-tree.sh",
        "run-duckdb.sh",
        "scripts/check-iceberg.sh",
        "scripts/test-serialized-codec.sh",
        "scripts/run-integration-test.sh",
    )
    for relative in scripts:
        path = validator.root / relative
        if path.is_file() and not path.stat().st_mode & 0o111:
            validator.errors.append(f"script is not executable: {relative}")
