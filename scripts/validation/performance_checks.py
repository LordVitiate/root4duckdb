"""Advisory source checks; compiler reports remain the inlining authority."""

from __future__ import annotations

import re
from pathlib import Path

from validation.project_validator import ProjectValidator


# Intentionally narrow: short, qualified, single-return methods in .cpp files.
# This is not a C++ parser or proof that a call is hot or missed inlining.
_SIMPLE_METHOD = re.compile(
    r"^[ \t]*(?:[\w:<>,*&]+[ \t]+)+(?P<name>\w+(?:::\w+)+)"
    r"\([^;{}]*?\)\s*(?:const\s*)?(?:noexcept\s*)?\{\s*"
    r"return\s+(?P<expression>[^;{}\n]+);\s*\}",
    re.MULTILINE,
)
_FORCED_INLINE = re.compile(r"\b(?:always_inline|__always_inline__|__forceinline)\b")
_COMMENTS = re.compile(r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'", re.DOTALL)


def _mask_comments_and_literals(text: str) -> str:
    return _COMMENTS.sub(lambda match: re.sub(r"[^\n]", " ", match.group()), text)


def inline_candidates(text: str, path: Path) -> list[str]:
    """Return source locations for human review, not build errors."""
    source = _mask_comments_and_literals(text)
    findings = []
    if path.suffix == ".cpp":
        for match in _SIMPLE_METHOD.finditer(source):
            expression = match.group("expression")
            if not match.group("name").startswith("std::") and len(expression.strip()) <= 100:
                line = source.count("\n", 0, match.start()) + 1
                findings.append(f"{path}:{line}: small out-of-line method {match.group('name')}; "
                                "check compiler report if hot")
    for match in _FORCED_INLINE.finditer(source):
        line = source.count("\n", 0, match.start()) + 1
        findings.append(f"{path}:{line}: forced inline; require measured justification")
    return findings


def check_performance(validator: ProjectValidator) -> None:
    """Review all project-owned C++ modules, without changing build status."""
    findings = []
    for directory in ("src", "include"):
        for source in sorted((validator.root / directory).rglob("*")):
            if source.suffix not in (".cpp", ".hpp", ".h", ".tpp") or not source.is_file():
                continue
            findings.extend(inline_candidates(source.read_text(), source.relative_to(validator.root)))
    print(f"INLINE REVIEW: {len(findings)} advisory findings (not verified missed inlining)")
    for finding in findings:
        print(f" - {finding}")
