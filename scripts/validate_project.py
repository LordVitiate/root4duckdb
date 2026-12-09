#!/usr/bin/env python3
"""Run repository structure, pipeline, and syntax checks."""

from __future__ import annotations

import argparse
from pathlib import Path

from validation.performance_checks import check_performance
from validation.pipeline_checks import check_pipeline
from validation.project_validator import ProjectValidator
from validation.structure_checks import check_structure
from validation.style_checks import check_style


def main() -> None:
    """Validate invariants without building external dependencies."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--performance', action='store_true', help='Report advisory inline candidates')
    args = parser.parse_args()
    validator = ProjectValidator(Path(__file__).resolve().parents[1])
    check_structure(validator)
    check_pipeline(validator)
    check_style(validator)
    if args.performance:
        check_performance(validator)
    validator.finish()


if __name__ == "__main__":
    main()
