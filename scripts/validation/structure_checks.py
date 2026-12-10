"""Project layout, source manifest, and build-boundary checks."""

from __future__ import annotations

import json
import re

from validation.project_validator import ProjectValidator


INDEX_VERSION = 12


def check_structure(validator: ProjectValidator) -> None:
    """Validate files, CMake source coverage, and dependency boundaries."""
    validator.require_files(_required_files())
    version = validator.read("VERSION").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        validator.errors.append("VERSION must use major.minor.patch")
    try:
        manifest_version = json.loads(validator.read("vcpkg.json"))["version-string"]
        if manifest_version != version:
            validator.errors.append(f"VERSION {version} differs from vcpkg.json {manifest_version}")
    except (ValueError, KeyError, TypeError):
        validator.errors.append("invalid vcpkg.json version-string")

    _check_obsolete_files(validator)
    _check_cmake_sources(validator)
    _check_iceberg_build(validator)
    _check_headers(validator)
    _check_class_ownership(validator)
    _check_matching_implementation_files(validator)
    _check_contract_ownership(validator)
    _check_entrypoint_layout(validator)
    _check_retired_reader_api(validator)
    _check_pvs_regressions(validator)
    _check_index_versions(validator)


def _required_files() -> tuple[str, ...]:
    """Return structural anchors rather than duplicating the CMake manifest."""
    return (
        ".clang-format",
        ".clang-tidy",
        "VERSION",
        "CMakeLists.txt",
        "scripts/architecture-inventory.py",
        "scripts/cpp-style.sh",
        "scripts/pvs_compile_db.py",
        "cmake/RootCompiler.cmake",
        "cmake/RootDependencies.cmake",
        "cmake/RootIceberg.cmake",
        "src/CMakeLists.txt",
        "include/root4duckdb/root4duckdb.hpp",
        "include/root4duckdb/root_pch.hpp",
        "include/root4duckdb/core/core.hpp",
        "include/root4duckdb/core/root_registration.hpp",
        "include/root4duckdb/core/root_file_open_result.hpp",
        "include/root4duckdb/reader/reader.hpp",
        "include/root4duckdb/reader/root_semantic_reader.hpp",
        "include/root4duckdb/reader/root_access_options.hpp",
        "include/root4duckdb/reader/root_primitive_memory.hpp",
        "include/root4duckdb/reader/root_branch_resolver.hpp",
        "include/root4duckdb/reader/root_streamer_members.hpp",
        "include/root4duckdb/reader/root_path_read_result.hpp",
        "include/root4duckdb/reader/root_path_reader_start_result.hpp",
        "include/root4duckdb/reader/root_read_result.hpp",
        "include/root4duckdb/reader/root_path.hpp",
        "include/root4duckdb/reader/root_scalar_actual.hpp",
        "include/root4duckdb/direct/root_scan_internal.hpp",
        "include/root4duckdb/direct/root_bind_strategy.hpp",
        "include/root4duckdb/direct/root_file_inspect_context.hpp",
        "include/root4duckdb/direct/root_scan_schema_builder.hpp",
        "include/root4duckdb/direct/root_browse_bind_strategy.hpp",
        "include/root4duckdb/direct/root_histogram_bind_strategy.hpp",
        "include/root4duckdb/direct/root_physical_bind_strategy.hpp",
        "include/root4duckdb/direct/root_semantic_bind_strategy.hpp",
        "include/root4duckdb/direct/root_missing_bind_strategy.hpp",
        "include/root4duckdb/direct/root_scan_entry.hpp",
        "include/root4duckdb/direct/root_scan_scalar_actual.hpp",
        "include/root4duckdb/direct/root_scan_special_modes.hpp",
        "include/root4duckdb/direct/root_scan_serialized_result.hpp",
        "include/root4duckdb/direct/root_scan_cursor.hpp",
        "include/root4duckdb/direct/root_scan_cache.hpp",
        "include/root4duckdb/direct/root_scan_selection.hpp",
        "include/root4duckdb/direct/root_scan_cached_mode.hpp",
        "include/root4duckdb/direct/root_scan_primitive_tree_mode.hpp",
        "include/root4duckdb/reader/root_numeric_writer.hpp",
        "include/root4duckdb/direct/root_scan_bind_data.hpp",
        "include/root4duckdb/direct/root_scan_global_state.hpp",
        "include/root4duckdb/direct/root_scan_local_state.hpp",
        "include/root4duckdb/dataset/root_dataset_scan_internal.hpp",
        "include/root4duckdb/dataset/root_dataset_bind_data.hpp",
        "include/root4duckdb/dataset/root_dataset_global_state.hpp",
        "include/root4duckdb/dataset/root_dataset_local_state.hpp",
        "include/root4duckdb/dataset/root_dataset_access_plan.hpp",
        "include/root4duckdb/dataset/root_dataset_materialization.hpp",
        "include/root4duckdb/dataset/root_dataset_catalog_types.hpp",
        "include/root4duckdb/dataset/root_dataset_filters.hpp",
        "include/root4duckdb/dataset/root_dataset_predicates.hpp",
        "include/root4duckdb/dataset/root_entry_selection.hpp",
        "include/root4duckdb/core/root_entry_intervals.hpp",
        "include/root4duckdb/dataset/root_path_predicates.hpp",
        "include/root4duckdb/index/root_index_pipeline.hpp",
        "include/root4duckdb/index/root_index_build_lock.hpp",
        "include/root4duckdb/index/root_index_build_options.hpp",
        "include/root4duckdb/index/root_index_compaction.hpp",
        "include/root4duckdb/index/root_index_reconciliation.hpp",
        "include/root4duckdb/index/root_index_recovery.hpp",
        "include/root4duckdb/index/root_index_build_status.hpp",
        "include/root4duckdb/index/root_index_file_plan.hpp",
        "include/root4duckdb/index/root_index_basket_accumulator.hpp",
        "include/root4duckdb/index/root_index_path_plan.hpp",
        "include/root4duckdb/index/root_index_staging.hpp",
        "include/root4duckdb/index/root_index_bind_data.hpp",
        "include/root4duckdb/index/root_index_global_state.hpp",
        "include/root4duckdb/index/root_file_index_metadata.hpp",
        "include/root4duckdb/join/root_join_bind_data.hpp",
        "include/root4duckdb/join/root_join_task.hpp",
        "include/root4duckdb/join/root_join_task_planner.hpp",
        "include/root4duckdb/join/root_join_global_state.hpp",
        "include/root4duckdb/join/root_join_local_state.hpp",
        "include/root4duckdb/join/root_join_values.hpp",
        "include/root4duckdb/histogram/root_histogram_internal.hpp",
        "include/root4duckdb/histogram/root_histogram_types.hpp",
        "include/root4duckdb/histogram/root_histogram_binder.hpp",
        "include/root4duckdb/histogram/root_histogram_materializer.hpp",
        "include/root4duckdb/serialized/root_serialized_codec_utils.hpp",
        "include/root4duckdb/serialized/root_serialized_plan_candidates.hpp",
        "include/root4duckdb/serialized/root_reader_mode.hpp",
        "scripts/lib/sql.sh",
        "scripts/production/pipeline_io.py",
        "scripts/production/plan_chunks.py",
        "scripts/production/index_chunk.sh",
        "scripts/production/validate_chunks.py",
        "scripts/package-release.sh",
        "test/loadable_extension_smoke.cpp",
        "test/production/test_control_plane.py",
    )


def _check_obsolete_files(validator: ProjectValidator) -> None:
    """Reject retired generators and dependency bootstraps."""
    obsolete = (
        "scripts/bootstrap-iceberg-cpp.sh",
        "scripts/ensure-iceberg-environment.sh",
        "src/root_iceberg_catalog.cpp",
        "scripts/production/commit_iceberg.sh",
        "scripts/production/compact_iceberg.sh",
        "scripts/production/cleanup_orphans.py",
        "src/index/root_index_evolution.cpp",
        "include/root4duckdb/index/root_index_evolution.hpp",
        "src/root_semantic_reader.cpp",
        "src/dataset/root_dataset_plan.cpp",
        "src/index/root_bloom.cpp",
        "src/serialized/root_serialized_reader_decode.cpp",
        "src/reader/root_offset_reader.cpp",
        "src/dataset/root_dataset_scan_types.cpp",
        "include/root4duckdb/dataset/root_dataset_pruning.hpp",
        "src/reader/root_path_reader_types.cpp",
        "src/root_serialized_branch_resolver.cpp",
        "include/root_serialized_branch_resolver.hpp",
        "include/root_serialized_codec_internal.hpp",
        "include/root_meta.hpp",
        "src/root_meta_generator.cpp",
        "cmake/RootSources.cmake",
        ".gitmodules",
        "src/root_scan.cpp",
        "src/root_lake_scan.cpp",
        "src/root_lake_index.cpp",
        "src/direct/root_scan_bind.cpp",
        "src/direct/root_scan_execute.cpp",
        "src/direct/root_scan_modes.cpp",
        "src/direct/root_scan_execution.cpp",
        "include/root4duckdb/direct/root_scan_execution.hpp",
        "src/direct/root_scan_state.cpp",
        "src/direct/root_scan_filter_pruning.cpp",
        "src/dataset/root_dataset_scan_bind.cpp",
        "src/dataset/root_dataset_execute.cpp",
        "src/dataset/root_dataset_scan_state.cpp",
        "src/dataset/root_dataset_explain.cpp",
        "src/index/root_index_bind.cpp",
        "src/index/root_index_publish.cpp",
        "include/root4duckdb/index/root_scalar_actual.hpp",
        "src/index/root_scalar_actual.cpp",
        "include/root4duckdb/histogram/root_histogram_reader.hpp",
        "src/histogram/root_histogram_reader.cpp",
        "src/histogram/root_histogram_row.cpp",
    )
    for relative in obsolete:
        if (validator.root / relative).exists():
            validator.errors.append(f"obsolete file remains: {relative}")


def _check_cmake_sources(validator: ProjectValidator) -> None:
    """Ensure each C++ implementation belongs to one build module."""
    top_cmake = validator.read("CMakeLists.txt")
    if "add_subdirectory(src)" not in top_cmake:
        validator.errors.append("top-level CMake does not load the source modules")

    compiled: list[str] = []
    module_cmake_files = sorted((validator.root / "src").rglob("CMakeLists.txt"))
    for cmake_file in module_cmake_files:
        relative_dir = cmake_file.parent.relative_to(validator.root)
        for filename in re.findall(r"\$\{CMAKE_CURRENT_SOURCE_DIR\}/([^\s)]+\.cpp)", cmake_file.read_text()):
            compiled.append((relative_dir / filename).as_posix())
    duplicates = sorted({source for source in compiled if compiled.count(source) > 1})
    for source in duplicates:
        validator.errors.append(f"C++ source is compiled more than once: {source}")
    compiled_set = set(compiled)
    for source in (validator.root / "src").rglob("*.cpp"):
        relative = source.relative_to(validator.root).as_posix()
        if relative not in compiled_set:
            validator.errors.append(f"uncompiled C++ source remains: {relative}")
    for relative in compiled_set:
        if not (validator.root / relative).is_file():
            validator.errors.append(f"CMake source is missing: {relative}")

    entrypoints = {
        "root_extension.cpp",
        "read_root.cpp",
        "root_build_index.cpp",
        "read_root_dataset.cpp",
        "root_dataset_stats.cpp",
    }
    root_sources = {path.name for path in (validator.root / "src").glob("*.cpp")}
    if root_sources != entrypoints:
        validator.errors.append(f"src root must contain only registration entrypoints: {sorted(root_sources)}")
    for module in ("core", "reader", "serialized", "direct", "index", "dataset", "join", "aggregate", "graph", "histogram", "iceberg"):
        if not (validator.root / "src" / module / "CMakeLists.txt").is_file():
            validator.errors.append(f"module CMake unit is missing: src/{module}/CMakeLists.txt")
    include_root = validator.root / "include/root4duckdb"
    if (validator.root / "src/include").exists():
        validator.errors.append("obsolete src/include directory remains after header relocation")
    for header in (validator.root / "src").rglob("*.hpp"):
        validator.errors.append(f"declaration header remains under src: {header.relative_to(validator.root)}")
    for header in (validator.root / "include").rglob("*.hpp"):
        if include_root not in header.parents and header != validator.root / "include/root_extension.hpp":
            validator.errors.append(f"header is outside the module include tree: {header.relative_to(validator.root)}")

    compiler = validator.read("cmake/RootCompiler.cmake")
    validator.require_tokens("compiler policy", compiler, (
        "target_precompile_headers",
        "root_pch.hpp",
        "cxx_std_17",
        "-Wall",
        "-Wextra",
        "-Wpedantic",
    ))
    if "cmake_minimum_required(VERSION 3.25)" not in top_cmake:
        validator.errors.append("CMake 3.25 minimum is required for the modular PCH build")
    validator.require_tokens("clang-format policy", validator.read(".clang-format"), (
        "ColumnLimit: 120",
        "InsertBraces: true",
        "AllowShortFunctionsOnASingleLine: None",
        "BinPackArguments: false",
        "BinPackParameters: false",
    ))


def _check_iceberg_build(validator: ProjectValidator) -> None:
    """Preserve the split shared and portable-static Iceberg contract."""
    iceberg_cmake = validator.read("cmake/RootIceberg.cmake")
    validator.require_tokens("RootIceberg.cmake", iceberg_cmake, (
        "ROOT4DUCKDB_ICEBERG_CORE",
        "ROOT4DUCKDB_ICEBERG_DATA",
        "ROOT4DUCKDB_ICEBERG_BUNDLE",
        "ROOT4DUCKDB_ICEBERG_SQL",
        "root4duckdb_use_shared_iceberg",
        "root4duckdb_embed_static_iceberg",
        "iceberg::iceberg_bundle_static",
        "iceberg::iceberg_sql_catalog_static",
        "--exclude-libs,ALL",
        "SKIP_BUILD_RPATH",
        "SKIP_PRECOMPILE_HEADERS",
    ))
    validator.reject_tokens("RootIceberg.cmake", iceberg_cmake, (
        "iceberg::iceberg_shared",
        "iceberg::iceberg_bundle_shared",
    ))

    iceberg_build = validator.read("build-iceberg.sh")
    validator.require_tokens("build-iceberg.sh", iceberg_build, (
        "-DICEBERG_BUILD_SHARED=ON",
        "-DICEBERG_BUILD_STATIC=ON",
        "-DICEBERG_BUILD_SQL_CATALOG=ON",
        "-DICEBERG_SQL_SQLITE=ON",
        "CMAKE_INSTALL_RPATH='$ORIGIN'",
        'ICEBERG_COMMIT="0284683f7e1dd5742913d5f0a7c4b48e445df7a4"',
    ))

    root_build = validator.read("build-root4duckdb.sh")
    if '"$PROJECT_DIR/build-iceberg.sh"' in root_build:
        validator.errors.append("ROOT4DuckDB build still invokes the Iceberg build implicitly")
    validator.require_tokens("build-root4duckdb.sh", root_build, (
        "scripts/check-iceberg.sh",
        "scripts/package-release.sh",
        "Unexpected direct ROOT/Iceberg dependency",
        "ROOT extension: 5/5 public functions registered",
    ))

    extension_config = validator.read("extension_config.cmake")
    validator.require_tokens("bootstrap isolation", extension_config, (
        "ROOT4DUCKDB_RUNTIME_BOOTSTRAP",
        "DONT_LINK",
    ))
    root_cmake = validator.read("CMakeLists.txt")
    validator.require_tokens("Iceberg target linkage", root_cmake, (
        "root4duckdb_use_shared_iceberg",
        "root4duckdb_embed_static_iceberg",
        "cmake/RootBootstrap.cmake",
    ))
    validator.require_tokens("Iceberg catalog filesystem ownership", validator.read(
        "src/iceberg/root_iceberg_catalog.cpp"
    ), ("#include <filesystem>", "namespace fs = std::filesystem;", "fs::is_regular_file"))


def _check_headers(validator: ProjectValidator) -> None:
    """Validate umbrella ownership and the ROOT include boundary."""
    common = validator.read("include/root4duckdb/core/root_lake_common.hpp")
    if f"ROOT_LAKE_INDEX_VERSION = {INDEX_VERSION}" not in common:
        validator.errors.append(f"common reader index version is not {INDEX_VERSION}")
    validator.reject_tokens("root_lake_common.hpp", common, (
        '#include "root_headers.hpp"',
        '#include "root_semantic_reader.hpp"',
        "class PathResolver",
        "class OffsetValueReader",
        "class RootObjectContext",
    ))

    root_headers = validator.read("include/root4duckdb/core/root_headers.hpp")
    validator.require_tokens("ROOT include boundary", root_headers, (
        '#include "Rtypes.h"',
        '#include "TBufferFile.h"',
        '#include "TBranchElement.h"',
        '#include "TLeaf.h"',
        '#include "TStreamerInfoActions.h"',
        '#include "TVirtualCollectionProxy.h"',
        "#undef BIT",
    ))
    validator.require_tokens("public umbrella", validator.read("include/root4duckdb/root4duckdb.hpp"), (
        '#include "root4duckdb/core/core.hpp"',
        '#include "root4duckdb/histogram/histogram.hpp"',
        '#include "root4duckdb/reader/reader.hpp"',
        '#include "root4duckdb/serialized/serialized.hpp"',
    ))



def _check_class_ownership(validator: ProjectValidator) -> None:
    for header in (validator.root / "include/root4duckdb").rglob("*.hpp"):
        classes = re.findall(r"^class (\w+)[^\n;]*\n\{", header.read_text(), re.MULTILINE)
        if len(classes) > 1:
            validator.errors.append(f"multiple classes in {header.relative_to(validator.root)}: {classes}")
    owners = {
        "RootScanExecutor": "include/root4duckdb/direct/root_scan_executor.hpp",
        "RootScanBinder": "include/root4duckdb/direct/root_scan_binder.hpp",
        "RootScanStateFactory": "include/root4duckdb/direct/root_scan_state_factory.hpp",
        "RootFileInspectContext": "include/root4duckdb/direct/root_file_inspect_context.hpp",
        "RootScanSchemaBuilder": "include/root4duckdb/direct/root_scan_schema_builder.hpp",
        "IRootBindStrategy": "include/root4duckdb/direct/root_bind_strategy.hpp",
        "RootBrowseBindStrategy": "include/root4duckdb/direct/root_browse_bind_strategy.hpp",
        "RootHistogramBindStrategy": "include/root4duckdb/direct/root_histogram_bind_strategy.hpp",
        "RootPhysicalBindStrategy": "include/root4duckdb/direct/root_physical_bind_strategy.hpp",
        "RootSemanticBindStrategy": "include/root4duckdb/direct/root_semantic_bind_strategy.hpp",
        "RootMissingBindStrategy": "include/root4duckdb/direct/root_missing_bind_strategy.hpp",
        "RootHistogramBinder": "include/root4duckdb/histogram/root_histogram_binder.hpp",
        "RootHistogramMaterializer": "include/root4duckdb/histogram/root_histogram_materializer.hpp",
        "RootPath": "include/root4duckdb/reader/root_path.hpp",
        "DatasetScanExecutor": "include/root4duckdb/dataset/root_dataset_scan_executor.hpp",
        "DatasetTaskPlanner": "include/root4duckdb/dataset/root_dataset_task_planner.hpp",
        "SerializedBasketReader": "include/root4duckdb/serialized/root_serialized_reader.hpp",
        "SerializedLeafReader": "include/root4duckdb/serialized/root_serialized_leaf_reader.hpp",
        "RootObjectContext": "include/root4duckdb/reader/root_object_context.hpp",
        "RootObjectReader": "include/root4duckdb/reader/root_object_reader.hpp",
        "RootEntryReader": "include/root4duckdb/reader/root_entry_reader.hpp",
        "RootIndexCoordinator": "include/root4duckdb/index/root_index_coordinator.hpp",
        "RootIndexBuildLock": "include/root4duckdb/index/root_index_build_lock.hpp",
        "RootBloomBuilder": "include/root4duckdb/index/root_bloom_builder.hpp",
        "RootBloomFilter": "include/root4duckdb/index/root_bloom_filter.hpp",
        "OffsetValueCursor": "include/root4duckdb/reader/root_offset_cursor.hpp",
        "OffsetValueReader": "include/root4duckdb/reader/root_offset_value_reader.hpp",
        "RootDebugOperationScope": "include/root4duckdb/core/root_debug_operation_scope.hpp",
        "RootFileHandle": "include/root4duckdb/core/root_file_opener.hpp",
        "RootScanExplain": "include/root4duckdb/direct/root_scan_explain.hpp",
        "RootIndexResultWriter": "include/root4duckdb/index/root_index_result_writer.hpp",
    }
    for name, path in owners.items():
        if not (validator.root / path).is_file():
            validator.errors.append(f"missing class header: {path}")
        elif not re.search(rf"\bclass {name}\b", validator.read(path)):
            validator.errors.append(f"{name} is not declared in {path}")
    implementation_owners = {
        "RootScanExecutor": "src/direct/root_scan_executor.cpp",
        "DatasetScanExecutor": "src/dataset/root_dataset_scan_executor.cpp",
        "RootScanBindData": "src/direct/root_scan_bind_data.cpp",
        "RootScanGlobalState": "src/direct/root_scan_global_state.cpp",
        "RootScanLocalState": "src/direct/root_scan_local_state.cpp",
        "RootScanStateFactory": "src/direct/root_scan_state_factory.cpp",
        "RootFileInspectContext": "src/direct/root_file_inspect_context.cpp",
        "RootScanSchemaBuilder": "src/direct/root_scan_schema_builder.cpp",
        "RootBrowseBindStrategy": "src/direct/root_browse_bind_strategy.cpp",
        "RootHistogramBindStrategy": "src/direct/root_histogram_bind_strategy.cpp",
        "RootPhysicalBindStrategy": "src/direct/root_physical_bind_strategy.cpp",
        "RootSemanticBindStrategy": "src/direct/root_semantic_bind_strategy.cpp",
        "RootMissingBindStrategy": "src/direct/root_missing_bind_strategy.cpp",
        "RootHistogramBinder": "src/histogram/root_histogram_binder.cpp",
        "RootHistogramMaterializer": "src/histogram/root_histogram_materializer.cpp",
        "RootPath": "src/reader/root_path.cpp",
        "DatasetGlobalState": "src/dataset/root_dataset_global_state.cpp",
        "DatasetLocalState": "src/dataset/root_dataset_local_state.cpp",
        "DatasetBindData": "src/dataset/root_dataset_bind_data.cpp",
        "DatasetTaskPlanner": "src/dataset/root_dataset_task_planner.cpp",
        "DatasetScanBinder": "src/dataset/root_dataset_scan_binder.cpp",
        "DatasetScanStateFactory": "src/dataset/root_dataset_scan_state_factory.cpp",
        "RootIoDiagnostic": "src/core/root_io_diagnostic.cpp",
        "RootDiagnosticScope": "src/core/root_diagnostic_scope.cpp",
        "RootAtomicTimingScope": "src/core/root_atomic_timing_scope.cpp",
        "RootFileUnavailableException": "src/core/root_file_unavailable_exception.cpp",
        "RootPrimitiveValue": "src/reader/root_primitive_value.cpp",
        "RootNumericBuffer": "src/reader/root_numeric_buffer.cpp",
        "PrimitiveDecoder": "src/serialized/root_primitive_decoder.cpp",
        "ReadResult": "src/reader/root_read_result.cpp",
        "RootBloomBuilder": "src/index/root_bloom_builder.cpp",
        "RootBloomFilter": "src/index/root_bloom_filter.cpp",
        "SerializedBasketReader": "src/serialized/root_serialized_reader.cpp",
        "SerializedLeafReader": "src/serialized/root_serialized_leaf_reader.cpp",
        "OffsetValueReader": "src/reader/root_offset_value_reader.cpp",
        "OffsetValueCursor": "src/reader/root_offset_cursor.cpp",
        "BuildIndexBindData": "src/index/root_index_bind_data.cpp",
        "RootIndexBinder": "src/index/root_index_binder.cpp",
        "BuildIndexGlobalState": "src/index/root_index_global_state.cpp",
        "RootIndexCoordinator": "src/index/root_index_coordinator.cpp",
        "RootIndexBuildLock": "src/index/root_index_build_lock.cpp",
        "RootIndexBasketAccumulator": "src/index/root_index_basket_accumulator.cpp",
        "RootFileIndexMetadata": "src/index/root_file_index_metadata.cpp",
        "RootIndexMetadataWriter": "src/index/root_index_metadata.cpp",
        "RootDebugOperationScope": "src/core/root_debug_operation_scope.cpp",
        "RootDebugLifetimeSentinel": "src/core/root_debug_lifetime_sentinel.cpp",
        "RootFileOpenResult": "src/core/root_file_open_result.cpp",
        "RootFileHandle": "src/core/root_file_opener.cpp",
        "RootAccessOptions": "src/reader/root_access_options.cpp",
        "RootPathReaderStartResult": "src/reader/root_path_reader_start_result.cpp",
        "RootPathReadResult": "src/reader/root_path_read_result.cpp",
        "RootScanExplain": "src/direct/root_scan_explain.cpp",
        "RootIndexResultWriter": "src/index/root_index_result_writer.cpp",
        "RootScalarActual": "src/reader/root_scalar_actual.cpp",
        "RootJoinBindData": "src/join/root_join_bind_data.cpp",
        "RootJoinGlobalState": "src/join/root_join_global_state.cpp",
        "RootJoinLocalState": "src/join/root_join_local_state.cpp",
        "RootJoinValues": "src/join/root_join_values.cpp",
        "SerializedReadPlan": "src/serialized/root_serialized_plan.cpp",
        "RootDatasetCatalog": "src/dataset/root_dataset_catalog.cpp",
        "RootInputResolver": "src/core/root_input_resolver.cpp",
        "RootPathReader": "src/reader/root_path_reader.cpp",
        "RootCompressedSectionReader": "src/reader/root_compressed_sections.cpp",
        "RootPhysicalBasket": "src/reader/root_physical_basket.cpp",
        "SerializedBasketCache": "src/serialized/root_serialized_basket_cache.cpp",
    }
    owner_names: dict[str, list[str]] = {}
    for name, owner in implementation_owners.items():
        owner_names.setdefault(owner, []).append(name)
    for owner, names in owner_names.items():
        if len(names) > 1:
            validator.errors.append(f"multiple owned implementations in {owner}: {sorted(names)}")
    for name, owner in implementation_owners.items():
        definition = re.compile(
            rf"(?ms)^\\s*(?:[\\w:<>,~*&]+\\s+)*\\b{name}::"
            rf"(?:~?{name}|[A-Za-z_]\\w*|operator(?:\\s+[\\w:<>&*]+|[^\\s(]+))\\s*\\([^;{{}}]*\\)"
            rf"\\s*(?:const\\s*)?(?:noexcept\\s*)?(?:\\x7b|=\\s*(?:default|delete)\\s*;)"
        )
        for source in (validator.root / "src").rglob("*.cpp"):
            relative = source.relative_to(validator.root).as_posix()
            if relative != owner and definition.search(source.read_text()):
                validator.errors.append(f"{name} implementation escapes {owner}: {relative}")
    index_builder = validator.read("src/index/root_index_builder.cpp")
    index_path_plan = validator.source_group(
        "include/root4duckdb/index/root_index_path_plan.hpp",
        "src/index/root_index_path_plan.cpp",
    )
    validator.reject_tokens("index builder metadata-plan ownership", index_builder, (
        "struct BasketAccumulator", "struct IndexedPathPlan", "void WriteSchemaRows(",
        "IndexedPathPlan PreparePath(", "void ApplyRootBasketMetadata(",
        "void ApplySerializedBasketMetadata(",
    ))
    validator.reject_tokens("index builder owner namespace", index_builder, (
        "namespace\n{\n\nRootIndexFilePlan InspectRootIndexFile",
    ))
    validator.require_tokens("index path-plan ownership", index_path_plan, (
        "struct RootIndexPathPlan", "RootPathReader reader", "PrepareRootIndexPath(",
        "WriteRootIndexSchemaRows(", "ApplyRootIndexRootBasketMetadata(",
        "ApplyRootIndexSerializedBasketMetadata(",
    ))

    coordinator = validator.read("src/index/root_index_coordinator.cpp")
    staging = validator.read("src/index/root_index_staging.cpp")
    validator.reject_tokens("index coordinator staging ownership", coordinator, (
        "class IndexBuildLock", "::flock(", '"request.json"', "std::ifstream",
        "std::ofstream", "PreserveFailedStaging(",
    ))
    validator.require_tokens("index staging ownership", staging, (
        "BuildRootIndexIdentity(", "ReadRootIndexResumeRequest(", "FindRootIndexResumeCandidate(",
        "WriteRootIndexResumeRequest(", "NextRootIndexCheckpointWorkerId(",
        "PreserveFailedRootIndexStaging(",
    ))
    validator.require_tokens("index build lock ownership", validator.read(
        "src/index/root_index_build_lock.cpp"
    ), ("RootIndexBuildLock::RootIndexBuildLock(", "RootIndexBuildLock::~RootIndexBuildLock()", "::flock("))

    validator.require_tokens("cached scan mode ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_cached_mode.hpp", "src/direct/root_scan_cached_mode.cpp"
    ), ("ResolveCachedIndexValue(", "CachedScalar(", "PassesCachedFilters(", "ProcessCachedEntry("))
    validator.require_tokens("primitive tree mode ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_primitive_tree_mode.hpp", "src/direct/root_scan_primitive_tree_mode.cpp"
    ), ("PassesPrimitiveTreeFilters(", "ProcessPrimitiveTree("))
    executor_source = validator.read("src/direct/root_scan_executor.cpp")
    if executor_source.count("manager.EnsureReady(") != 1 or executor_source.count("RunFileLoop(") != 3:
        validator.errors.append("direct scan file lifecycle must have one driver")
    traversal = validator.read("src/reader/root_offset_value_reader.cpp")
    if traversal.count("PrepareContainerAccess(level, proxy, size)") != 1:
        validator.errors.append("ROOT object container traversal is duplicated")
    validator.require_tokens("scan numeric writer ownership", validator.source_group(
        "include/root4duckdb/reader/root_numeric_writer.hpp", "src/reader/root_numeric_writer.cpp"
    ), ("WriteNumericValue(",))
    validator.require_tokens("scan entry ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_entry.hpp", "src/direct/root_scan_entry.cpp"
    ), ("ClaimEntryBatch(", "CheckedRootEntryId("))
    validator.require_tokens("scan scalar actual ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_scalar_actual.hpp", "src/direct/root_scan_scalar_actual.cpp"
    ), ("PrimitiveScalarActual(",))
    validator.require_tokens("special scan mode ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_special_modes.hpp", "src/direct/root_scan_special_modes.cpp"
    ), ("ProcessHistogramMode(", "ProcessBrowseMode("))
    validator.require_tokens("serialized result ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_serialized_result.hpp", "src/direct/root_scan_serialized_result.cpp"
    ), ("RecordDirectSerializedCounters(", "MaterializeSerializedResult("))
    validator.require_tokens("scan cursor ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_cursor.hpp", "src/direct/root_scan_cursor.cpp"
    ), ("ReadCursorPage(", "EndEntryCursors("))
    validator.require_tokens("scan cache ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_cache.hpp", "src/direct/root_scan_cache.cpp"
    ), ("ReadAndCacheEntry(",))
    validator.require_tokens("scan selection ownership", validator.source_group(
        "include/root4duckdb/direct/root_scan_selection.hpp", "src/direct/root_scan_selection.cpp"
    ), ("ReadAndCacheSelectedEntry(",))

    for header in (
        "include/root4duckdb/direct/root_scan_executor.hpp",
        "include/root4duckdb/direct/root_scan_state_factory.hpp",
        "include/root4duckdb/direct/root_scan_explain.hpp",
        "include/root4duckdb/direct/root_scan_pruning.hpp",
    ):
        validator.reject_tokens("direct public API types-umbrella dependency: " + header,
                                validator.read(header), ("root_scan_types.hpp",))
    for header in (
        "include/root4duckdb/dataset/root_dataset_scan_binder.hpp",
        "include/root4duckdb/dataset/root_dataset_scan_executor.hpp",
        "include/root4duckdb/dataset/root_dataset_scan_state_factory.hpp",
        "include/root4duckdb/dataset/root_dataset_scan_explain.hpp",
        "include/root4duckdb/dataset/root_dataset_task_planner.hpp",
    ):
        validator.reject_tokens("dataset public API types-umbrella dependency: " + header,
                                validator.read(header), ("root_dataset_scan_types.hpp",))
    validator.reject_tokens("join bind dataset-umbrella dependency",
        validator.read("include/root4duckdb/join/root_join_bind_data.hpp"), ("root_dataset_scan_types.hpp",))
    validator.require_tokens("join global state API dependency",
        validator.read("include/root4duckdb/join/root_join_global_state.hpp"), ("duckdb/function/table_function.hpp",))

    direct = validator.read("include/root4duckdb/direct/root_scan_types.hpp")
    validator.reject_tokens("direct types include-cycle regression", direct, (
        "root_scan_bind_data.hpp", "root_scan_global_state.hpp", "root_scan_local_state.hpp",
    ))
    for contract in (
        "include/root4duckdb/direct/root_scan_bind_data.hpp",
        "include/root4duckdb/direct/root_scan_global_state.hpp",
        "include/root4duckdb/direct/root_scan_local_state.hpp",
    ):
        validator.require_tokens("direct contract types dependency: " + contract,
                                 validator.read(contract), ("root_scan_types.hpp",))
    if "namespace duckdb::rootlake::direct" not in direct:
        validator.errors.append("direct scan namespace differs from duckdb::rootlake::direct")
    validator.reject_tokens("root_scan_types.hpp", direct, ("class Expression;", "class LogicalGet;",
                                                            "PrimitiveScalarActual("))
    pruning = validator.read("include/root4duckdb/direct/root_scan_pruning.hpp")
    validator.require_tokens("root_scan_pruning.hpp", pruning,
                             ("namespace duckdb\n{", "class Expression;", "class LogicalGet;"))
    validator.reject_tokens("DatasetScanExecutor public API", validator.read(
        "include/root4duckdb/dataset/root_dataset_scan_executor.hpp"
    ), ("ValidateAccessPlan",))
    validator.require_tokens("dataset access-plan validator", validator.read(
        "include/root4duckdb/dataset/root_dataset_access_plan.hpp"
    ), ("void ValidateDatasetAccessPlan(",))
    validator.require_tokens("dataset access-plan validator implementation", validator.read(
        "src/dataset/root_dataset_access_plan.cpp"
    ), ("void ValidateDatasetAccessPlan(",))
    join_execute = validator.read("src/join/root_join_execute.cpp")
    validator.require_tokens("join access-plan validation", join_execute, (
        'root_dataset_access_plan.hpp', "ValidateDatasetAccessPlan("
    ))
    validator.reject_tokens("join executor coupling", join_execute, ("root_dataset_scan_executor.hpp",))
    for path in ("include/root4duckdb/direct/root_scan_internal.hpp",
                 "include/root4duckdb/dataset/root_dataset_scan_internal.hpp"):
        if re.search(r"\bclass (?:RootScanExecutor|DatasetScanExecutor)\b", validator.read(path)):
            validator.errors.append(f"scan executor remains in umbrella header: {path}")



def _check_matching_implementation_files(validator: ProjectValidator) -> None:
    """Keep methods in the source file matching their owning header when that source exists."""
    sources = {
        source.relative_to(validator.root).as_posix(): source.read_text()
        for source in (validator.root / "src").rglob("*.cpp")
    }
    for header in (validator.root / "include/root4duckdb").rglob("*.hpp"):
        relative = header.relative_to(validator.root)
        if len(relative.parts) < 4:
            continue
        module = relative.parts[2]
        expected = f"src/{module}/{header.stem}.cpp"
        if expected not in sources:
            continue
        types = re.findall(r"^(?:class|struct)\s+(\w+)[^;\n]*\n?\s*\{", header.read_text(), re.MULTILINE)
        for name in types:
            definition = re.compile(
                rf"(?ms)^\s*(?:[\w:<>,~*&]+\s+)*\b{name}::"
                rf"(?:~?{name}|[A-Za-z_]\w*|operator(?:\s+[\w:<>&*]+|[^\s(]+))\s*\([^;{{}}]*\)"
                rf"\s*(?:const\s*)?(?:noexcept\s*)?(?:\x7b|=\s*(?:default|delete)\s*;)"
            )
            for source, text in sources.items():
                if source != expected and definition.search(text):
                    validator.errors.append(f"{name} implementation escapes matching source {expected}: {source}")


def _check_contract_ownership(validator: ProjectValidator) -> None:
    """Keep standalone contract types in headers matching their implementations."""
    owners = {
        "RootFileOpenResult": "include/root4duckdb/core/root_file_open_result.hpp",
        "RootAccessOptions": "include/root4duckdb/reader/root_access_options.hpp",
        "RootPathReaderStartResult": "include/root4duckdb/reader/root_path_reader_start_result.hpp",
        "RootPathReadResult": "include/root4duckdb/reader/root_path_read_result.hpp",
        "ReadResult": "include/root4duckdb/reader/root_read_result.hpp",
        "ResolvedRootPath": "include/root4duckdb/reader/root_branch_resolver.hpp",
        "RootScanBindData": "include/root4duckdb/direct/root_scan_bind_data.hpp",
        "RootScanGlobalState": "include/root4duckdb/direct/root_scan_global_state.hpp",
        "RootScanLocalState": "include/root4duckdb/direct/root_scan_local_state.hpp",
        "DatasetBindData": "include/root4duckdb/dataset/root_dataset_bind_data.hpp",
        "DatasetGlobalState": "include/root4duckdb/dataset/root_dataset_global_state.hpp",
        "DatasetLocalState": "include/root4duckdb/dataset/root_dataset_local_state.hpp",
        "RootIndexBuildOptions": "include/root4duckdb/index/root_index_build_options.hpp",
        "RootIndexBuildStatus": "include/root4duckdb/index/root_index_build_status.hpp",
        "RootIndexFilePlan": "include/root4duckdb/index/root_index_file_plan.hpp",
        "BuildIndexBindData": "include/root4duckdb/index/root_index_bind_data.hpp",
        "BuildIndexGlobalState": "include/root4duckdb/index/root_index_global_state.hpp",
        "RootScalarActual": "include/root4duckdb/reader/root_scalar_actual.hpp",
        "RootFileIndexMetadata": "include/root4duckdb/index/root_file_index_metadata.hpp",
        "RootJoinBindData": "include/root4duckdb/join/root_join_bind_data.hpp",
        "RootJoinTask": "include/root4duckdb/join/root_join_task.hpp",
        "RootJoinGlobalState": "include/root4duckdb/join/root_join_global_state.hpp",
        "RootJoinLocalState": "include/root4duckdb/join/root_join_local_state.hpp",
        "RootJoinValues": "include/root4duckdb/join/root_join_values.hpp",
        "SerializedReadPlan": "include/root4duckdb/serialized/root_serialized_plan.hpp",
    }
    headers = tuple((validator.root / "include/root4duckdb").rglob("*.hpp"))
    for name, owner in owners.items():
        definition = re.compile(r"\bstruct\s+" + re.escape(name) + r"\b[^;{}]*\{", re.DOTALL)
        if not definition.search(validator.read(owner)):
            validator.errors.append(f"{name} is not defined in {owner}")
        for header in headers:
            relative = header.relative_to(validator.root).as_posix()
            if relative != owner and definition.search(header.read_text()):
                validator.errors.append(f"{name} definition escapes {owner}: {relative}")

    reader_mode = validator.read("include/root4duckdb/serialized/root_reader_mode.hpp")
    if "enum class RootReaderMode" not in reader_mode:
        validator.errors.append("RootReaderMode is not declared in root_reader_mode.hpp")
    serialized_plan = validator.read("include/root4duckdb/serialized/root_serialized_plan.hpp")
    validator.reject_tokens("reader-mode ownership", serialized_plan, (
        "enum class RootReaderMode",
        "ParseRootReaderMode(",
        "RootReaderModeName(",
        "WarnRootFallbackOnce(",
    ))
    index_types = validator.read("include/root4duckdb/index/root_index_types.hpp")
    validator.require_tokens("index phase ownership", index_types, ("enum class IndexBuildPhase",))
    validator.reject_tokens("index types umbrella regression", index_types, (
        "root_index_bind_data.hpp", "root_index_global_state.hpp", "root_index_builder.hpp",
        "root_iceberg_catalog.hpp", "root_dictionary.hpp", "root_input_resolver.hpp",
        "duckdb/main/connection.hpp", "<filesystem>", "<thread>", "<mutex>",
    ))
    validator.reject_tokens("index bind-data umbrella dependency",
        validator.read("include/root4duckdb/index/root_index_bind_data.hpp"), ("root_index_types.hpp",))
    validator.require_tokens("index global phase dependency",
        validator.read("include/root4duckdb/index/root_index_global_state.hpp"), ("root_index_types.hpp",))
    validator.require_tokens("index recovery explicit dependencies",
        validator.read("src/index/root_index_recovery.cpp"),
        ("root_file_metadata.hpp", "root_lake_common.hpp", "duckdb/main/connection.hpp", "namespace fs = std::filesystem"))
    validator.require_tokens("index evolution ownership",
        validator.source_group("include/root4duckdb/index/root_index_reconciliation.hpp",
                               "src/index/root_index_reconciliation.cpp"),
        ("RootIndexReconciliation::Write(", "root_iceberg_catalog.hpp",
         "duckdb/main/connection.hpp", "namespace fs = std::filesystem"))
    validator.require_tokens("index recovery ownership",
        validator.source_group("include/root4duckdb/index/root_index_recovery.hpp",
                               "src/index/root_index_recovery.cpp"),
        ("RestoreCheckpoints(", "root_file_metadata.hpp", "root_lake_common.hpp",
         "duckdb/main/connection.hpp", "namespace fs = std::filesystem"))
    validator.reject_tokens("publisher evolution ownership",
        validator.read("include/root4duckdb/index/root_index_publisher.hpp"),
        ("PrepareRootIcebergPathSources(",))
    validator.reject_tokens("pipeline utils recovery ownership",
        validator.read("include/root4duckdb/index/root_index_pipeline_utils.hpp"),
        ("RestoreCheckpoints(",))

    index_metadata = validator.read("include/root4duckdb/index/root_index_metadata.hpp")
    validator.reject_tokens("index metadata writer ownership", index_metadata, ("CompactRootIndexParquet(",))
    validator.require_tokens("index compaction ownership", validator.source_group(
        "include/root4duckdb/index/root_index_compaction.hpp",
        "src/index/root_index_compaction.cpp",
    ), ("CompactRootIndexParquet(", "read_parquet(", "union_by_name=true"))
    file_metadata_include = '#include "root4duckdb/index/root_file_index_metadata.hpp"'
    if index_metadata.find(file_metadata_include) > index_metadata.find("namespace duckdb"):
        validator.errors.append("root_file_index_metadata.hpp include escaped into namespace duckdb")

    semantic_types_impl = validator.read("src/reader/root_semantic_types.cpp")
    validator.reject_tokens("semantic type memory-decoder ownership", semantic_types_impl, (
        "LoadRootPrimitive", "ReadPrimitiveValue(", "ReadPrimitiveAsDouble(", "std::memcpy(",
    ))
    validator.require_tokens("primitive memory ownership", validator.source_group(
        "include/root4duckdb/reader/root_primitive_memory.hpp",
        "src/reader/root_primitive_memory.cpp",
    ), ("ReadPrimitiveValue(", "ReadPrimitiveAsDouble(", "LoadRootPrimitive", "std::memcpy("))

    serialized_plan_header = validator.read("include/root4duckdb/serialized/root_serialized_plan.hpp")
    validator.reject_tokens("serialized plan umbrella regression", serialized_plan_header, (
        "root_semantic_reader.hpp", "root_serialized_basket_cache.hpp", "root_reader_mode.hpp",
        "root_lake_common.hpp",
    ))
    path_reader_header = validator.read("include/root4duckdb/reader/root_path_reader.hpp")
    validator.reject_tokens("path reader semantic umbrella regression", path_reader_header, (
        "root_semantic_reader.hpp",
    ))
    validator.require_tokens("path reader explicit interface declarations", path_reader_header, (
        "struct ReadResult;", "struct RootAtomicTimingStage;",
    ))

    object_reader = validator.read("include/root4duckdb/reader/root_object_reader.hpp")
    validator.reject_tokens("branch-resolver ownership", object_reader, (
        "struct ResolvedRootPath",
        "ResolveRootPath(",
        "DescribePhysicalPath(",
        "FindPhysicalBranch(",
        "SchemaFingerprint(",
    ))


def _check_entrypoint_layout(validator: ProjectValidator) -> None:
    """Keep public registrations and owner entry points visible before implementation details."""
    registrations = {
        "src/read_root.cpp": ("RegisterReadRoot", "ReadRootBind"),
        "src/root_build_index.cpp": ("RegisterRootBuildIndex", "RootBuildIndexBind"),
        "src/read_root_dataset.cpp": ("RegisterReadRootDataset", "ReadRootDatasetBind"),
        "src/root_dataset_stats.cpp": ("RegisterRootDatasetStats", "DatasetStatsBind"),
        "src/direct/root_describe.cpp": ("RegisterRootDescribe", "RootDescribeBind"),
        "src/iceberg/root_iceberg_catalog.cpp": ("RegisterRootIcebergCatalog", "CatalogInspectBind"),
        "src/join/root_join_optimizer.cpp": ("RegisterRootJoinOptimizer", "OptimizeJoin"),
        "src/graph/graph_selection_optimizer.cpp": ("RegisterGraphSelectionOptimizer", "OptimizeSelection"),
    }
    for path, (registration, callback) in registrations.items():
        source = validator.read(path)
        registration_token = f"void {registration}(ExtensionLoader& loader)"
        if source.count(registration_token) != 1:
            validator.errors.append(f"registration must appear exactly once in {path}: {registration}")
            continue
        registration_pos = source.find(f"{registration_token}\n{{")
        callback_pos = source.find(f"{callback}(", registration_pos + 1)
        if registration_pos < 0 or callback_pos < 0 or registration_pos > callback_pos:
            validator.errors.append(f"registration is not before callback implementations in {path}")

    dataset_entrypoint = validator.read("src/read_root_dataset.cpp")
    stats_entrypoint = validator.read("src/root_dataset_stats.cpp")
    validator.reject_tokens("focused dataset entrypoints", dataset_entrypoint, (
        "RegisterRootDatasetFunctions",
        "DatasetStatsBindData",
        "DatasetStatsScan(",
    ))
    validator.reject_tokens("focused dataset stats entrypoint", stats_entrypoint, (
        "RegisterRootDatasetFunctions",
        "ReadRootDatasetScan(",
    ))

    owners = {
        "src/direct/root_scan_binder.cpp": ("RootScanBinder::Bind(", "RootScanBinder::ConfigureOptions("),
        "src/direct/root_scan_executor.cpp": ("RootScanExecutor::Execute(", "} // namespace duckdb::rootlake::direct"),
        "src/dataset/root_dataset_scan_executor.cpp": ("DatasetScanExecutor::Scan(", "DatasetScanExecutor::Progress("),
        "src/index/root_index_publisher.cpp": ("RootIndexPublisher::Publish(", "} // namespace duckdb::rootlake"),
    }
    for path, (entry, detail) in owners.items():
        source = validator.read(path)
        entry_pos = source.find(entry)
        detail_pos = source.find(detail)
        if entry_pos < 0 or detail_pos < 0 or entry_pos > detail_pos:
            validator.errors.append(f"owner entry point is not first in {path}")

    ordered_methods = {
        "src/dataset/root_dataset_catalog.cpp": (
            "CatalogRelationSQL(",
            "RootDatasetCatalog::RootDatasetCatalog(",
            "RootDatasetCatalog::LoadSchemas(",
            "RootDatasetCatalog::ResolveSources(",
        ),
        "src/core/root_input_resolver.cpp": (
            "RootInputResolver::RootInputResolver(",
            "RootInputResolver::Resolve(",
            "RootInputResolver::IsRootFileName(",
            "std::string TrimInput(std::string value)\n{",
        ),
        "src/dataset/root_dataset_scan_state_factory.cpp": (
            "DatasetScanStateFactory::Cardinality(",
            "DatasetScanStateFactory::CreateGlobal(",
            "DatasetScanStateFactory::CreateLocal(",
        ),
        "src/reader/root_entry_reader.cpp": (
            "RootEntryReader::RootEntryReader(",
            "RootEntryReader::Begin(",
            "RootEntryReader::LoadCount(",
        ),
        "src/reader/root_object_context.cpp": (
            "RootObjectContext::RootObjectContext()",
            "RootObjectContext::~RootObjectContext()",
            "RootObjectContext::Bind(",
            "RootObjectContext::CurrentObject(",
        ),
        "src/index/root_index_coordinator.cpp": (
            "RootIndexCoordinator::Run(",
            "RootIndexCoordinator::ConfigureRuntime(",
        ),
        "src/serialized/root_serialized_leaf_reader.cpp": (
            "SerializedLeafReader::Decode(",
            "SerializedLeafReader::EnsureScratch(",
        ),
        "src/reader/root_path_reader.cpp": (
            "RootPathReader::BeginNumericEntry(",
            "RootPathReader::CurrentBasketInfo(",
            "RootPathReader::CollectTypedFlat(",
            "RootPathReader::BeginSerializedPage(",
        ),
        "src/reader/root_compressed_sections.cpp": (
            "RootCompressedSectionReader::EntrySlice(",
            "RootCompressedSectionReader::LoadSection(",
        ),
        "src/reader/root_physical_basket.cpp": (
            "RootPhysicalBasket::Inspect(",
            "RootPhysicalBasket::Load(",
            "RootPhysicalBasket::EntrySlice(",
            "RootPhysicalBasket::Reset(",
        ),
        "src/reader/root_object_reader.cpp": (
            "RootObjectReader::Bind(",
            "RootObjectReader::Reset(",
            "RootObjectReader::Read(",
            "RootObjectReader::IsBound(",
            "RootObjectReader::File(",
        ),
        "src/reader/root_basket_prefetch.cpp": (
            "RootBasketPrefetchQueue::StartEntries(",
            "RootBasketPrefetchQueue::EnableSequentialCache(",
            "RootBasketPrefetchQueue::QueueEntryWindow(",
        ),
        "src/serialized/root_serialized_reader.cpp": (
            "SerializedBasketReader::Decode(",
            "SerializedBasketReader::BeginPagedEntry(",
            "SerializedBasketReader::IsBound(",
            "SerializedBasketReader::EntrySlice(",
        ),
        "src/serialized/root_serialized_basket_cache.cpp": (
            "SerializedBasketCache::EntrySlice(",
            "SerializedBasketCache::CurrentBasketInfo(",
            "SerializedBasketCache::LoadBasket(",
        ),
        "src/join/root_join_execute.cpp": (
            "RootJoinInit(",
            "RootJoinScan(",
            "const DatasetBindData& Side(const RootJoinBindData& bind, bool left)\n{",
        ),
    }
    for path, markers in ordered_methods.items():
        source = validator.read(path)
        positions = [source.find(marker) for marker in markers]
        if any(position < 0 for position in positions) or positions != sorted(positions):
            validator.errors.append(f"public/private implementation order drifted in {path}")

    input_resolver = validator.read("src/core/root_input_resolver.cpp")
    validator.require_tokens("input resolver helper boundary", input_resolver, (
        "bool IsImplicitList(const std::string& path)",
        "if (RootInputResolver::IsRemoteUri(path))",
        "std::string RemoteGlobFailure(",
    ))
    validator.reject_tokens("input resolver helper boundary", input_resolver, (
        "bool IsImplicitList(const std::string& path)\n{\nRootInputResolver::RootInputResolver",
    ))
    object_context = validator.read("src/reader/root_object_context.cpp")
    if object_context.count("RootObjectContext::CurrentObject() const") != 1:
        validator.errors.append("RootObjectContext::CurrentObject must have exactly one implementation")

    serialized_plan_impl = validator.read("src/serialized/root_serialized_plan.cpp")
    serialized_deep_impl = validator.read("src/serialized/root_serialized_deep.cpp")
    validator.require_tokens("serialized plan implementation ownership", serialized_plan_impl, (
        "SerializedReadPlan::Supported() const",
        "SerializedReadPlan::Reject(",
    ))
    validator.reject_tokens("serialized deep implementation ownership", serialized_deep_impl, (
        "SerializedReadPlan::Supported() const",
        "SerializedReadPlan::Reject(",
    ))
    serialized_plan_builder = validator.read("src/serialized/root_serialized_plan.cpp")
    serialized_branch_plan = validator.read("src/serialized/root_serialized_branch_plan.cpp")
    serialized_nested_plan = validator.read("src/serialized/root_serialized_nested_plan.cpp")
    validator.require_tokens("serialized branch-plan ownership", serialized_branch_plan, (
        "IsTopObjectBranch(", "ConfigureLeafProjection(", "ConfigureCollectionBranchProjection(",
        "ConfigureInlineObjectBranchProjection(", "ConfigureRootProjection(",
    ))
    validator.require_tokens("serialized nested-plan ownership", serialized_nested_plan, (
        "ConfigureNestedFixedProjection(", "SERIALIZED.NESTED_FIXED_PLAN_REJECT",
    ))
    validator.reject_tokens("serialized planner helper ownership", serialized_plan_builder, (
        "bool ConfigureLeafProjection(", "bool ConfigureCollectionBranchProjection(",
        "bool ConfigureInlineObjectBranchProjection(", "bool ConfigureRootProjection(",
        "bool ConfigureNestedFixedProjection(",
    ))
    validator.reject_tokens("serialized planner dependency direction", serialized_plan_builder, (
        "root_serialized_reader.hpp",
    ))

    join_execute_impl = validator.read("src/join/root_join_execute.cpp")
    validator.reject_tokens("join execution state ownership", join_execute_impl, (
        "struct RootJoinTask", "struct RootJoinGlobal", "struct RootJoinLocal",
        "struct JoinValues", "struct RootIndicesHash",
    ))
    validator.reject_tokens("join execution planning ownership", join_execute_impl, (
        "void PlanJoinedTasks(", "DatasetTaskPlanner planner", "DatasetGlobalState left(",
    ))
    validator.require_tokens("join task planner ownership", validator.read(
        "src/join/root_join_task_planner.cpp"
    ), ("void PlanTasks(", "DatasetTaskPlanner planner", "DatasetGlobalState left(", "state.tasks.push_back("))
    validator.reject_tokens("join task planner executor coupling", validator.read(
        "src/join/root_join_task_planner.cpp"
    ), ("Side(bind", "root_join_execute.cpp"))
    validator.require_tokens("join global state ownership", validator.read(
        "src/join/root_join_global_state.cpp"
    ), ("RootJoinGlobalState::MaxThreads() const",))
    validator.require_tokens("join value ownership", validator.read(
        "src/join/root_join_values.cpp"
    ), ("RootJoinValues::Append(",))
    validator.require_tokens("join local state ownership", validator.read(
        "src/join/root_join_local_state.cpp"
    ), ("RootJoinLocalState::RootJoinLocalState()", "RootJoinLocalState::~RootJoinLocalState()"))

    join_bind_impl = validator.read("src/join/root_join_bind_data.cpp")
    validator.require_tokens("join bind-data implementation ownership", join_bind_impl, (
        "RootJoinBindData::Copy() const",
        "RootJoinBindData::SupportStatementCache() const",
    ))
    validator.reject_tokens("join executor bind-data ownership", validator.read("src/join/root_join_execute.cpp"), (
        "RootJoinBindData::Copy() const",
        "RootJoinBindData::SupportStatementCache() const",
    ))

    direct_executor = validator.read("src/direct/root_scan_executor.cpp")
    validator.reject_tokens("direct executor ownership", direct_executor, ("namespace execution",))
    validator.reject_tokens("direct helper executor ownership", validator.source_group(
        "src/direct/root_scan_entry.cpp", "src/direct/root_scan_scalar_actual.cpp",
        "src/direct/root_scan_special_modes.cpp", "src/direct/root_scan_serialized_result.cpp",
        "src/direct/root_scan_cursor.cpp", "src/direct/root_scan_cache.cpp", "src/direct/root_scan_selection.cpp",
    ), ("RootScanExecutor::Execute(",))
    dataset_executor = validator.read("src/dataset/root_dataset_scan_executor.cpp")
    dataset_types = validator.read("include/root4duckdb/dataset/root_dataset_scan_types.hpp")
    validator.reject_tokens("dataset scan types umbrella regression", dataset_types, (
        "root_dataset_bind_data.hpp", "root_dataset_global_state.hpp", "root_dataset_local_state.hpp",
        "root_dataset_catalog.hpp", "root_runtime_settings.hpp", "root_iceberg_catalog.hpp",
        "root_basket_prefetch.hpp", "root_path_reader.hpp", "duckdb/main/connection.hpp",
    ))
    dataset_local_header = validator.read("include/root4duckdb/dataset/root_dataset_local_state.hpp")
    validator.reject_tokens("dataset local namespace nesting regression", dataset_local_header, (
        "namespace duckdb::rootlake\n{\nclass RootBasketPrefetchQueue;\nclass RootIoDiagnostic;\n\nnamespace duckdb::rootlake",
    ))

    dataset_execution = validator.read("src/dataset/root_dataset_execution.cpp")
    dataset_materialization = validator.read("src/dataset/root_dataset_materialization.cpp")
    validator.reject_tokens("dataset executor ownership", dataset_executor, ("namespace dataset_execution",))
    validator.reject_tokens("dataset execution ownership", dataset_execution, (
        "DatasetScanExecutor::Scan(", "EmitProjectedRow(", "EmitProjectedTypedRow(", "SetDoubleAsType(",
    ))
    validator.reject_tokens("dataset execution dependency direction", dataset_execution, (
        "root_dataset_scan_executor.hpp",
    ))
    validator.reject_tokens("retired numeric output paths", validator.source_group(
        "src/dataset/*.cpp", "src/join/*.cpp", "src/direct/*.cpp"
    ), ("EmitProjectedTypedRow(", "SetDoubleAsType(", "SetPrimitiveAsType(", "PrimitiveAsValue("))
    validator.require_tokens("dataset materialization ownership", dataset_materialization, (
        "EmitProjectedRow(", "WriteNumericValue(",
        "ReserveOutputRows(",
    ))


def _check_retired_reader_api(validator: ProjectValidator) -> None:
    """Reject call sites for reader APIs removed by the ownership split."""
    pattern = re.compile(r"RootPrimitiveValue\s*::\s*(?:FromPointer|FromDouble)")
    for path in (validator.root / "src").rglob("*.cpp"):
        if pattern.search(path.read_text()):
            relative = path.relative_to(validator.root)
            validator.errors.append(f"retired RootPrimitiveValue conversion API remains: {relative}")




def _check_pvs_regressions(validator: ProjectValidator) -> None:
    """Reject unsafe forms previously caught by static analysis."""
    partition = validator.read("src/iceberg/root_iceberg_partition.cpp")
    validator.reject_tokens("partition receipt C++23 comparison", partition, (
        'receipt.at("source") != source_hash',
        'receipt.at("field") != field',
    ))
    validator.require_tokens("partition receipt typed comparison", partition, (
        'receipt.at("source") != nlohmann::json(source_hash)',
        'receipt.at("field") != nlohmann::json(field)',
    ))
    read_root = validator.read("src/read_root.cpp")
    validator.require_tokens("read_root binder", read_root, ("RootScanBinder().Bind(",))
    validator.reject_tokens("read_root binder", read_root, ("ReadRootBinder",))
    file_manager = validator.read("src/direct/root_scan_file_manager.cpp")
    validator.reject_tokens("direct reader insertion", file_manager, (
        "root_readers.emplace(root_class_name, std::move(reader))",
    ))
    validator.require_tokens("direct reader insertion", file_manager, (
        "root_readers.try_emplace(root_class_name, std::move(reader))",
    ))
    dataset_materialization = validator.read("src/dataset/root_dataset_materialization.cpp")
    if dataset_materialization.count("if (indices && index_position < index_count)") != 1:
        validator.errors.append("dataset projected-index writes lost null guards")
    branch_resolver = validator.read("src/reader/root_branch_resolver.cpp")
    physical_resolver = validator.read("src/reader/root_physical_branch_resolver.cpp")
    validator.require_tokens("common physical branch traversal", physical_resolver, ("VisitPhysicalBranches(",))
    validator.require_tokens("physical resolver direct text dependency", physical_resolver, (
        '#include "root4duckdb/core/root_text.hpp"',
    ))
    validator.reject_tokens("physical traversal ownership", branch_resolver, ("VisitPhysicalBranches(",))
    validator.require_tokens("common streamer traversal", validator.read("src/reader/root_streamer_members.cpp"),
                             ("VisitStreamerMembers(", "FindStreamerMember(", "CollectStreamerMemberNames(",
                              "FindDirectStreamerMember("))
    for path in ("root_serialized_plan.cpp", "root_serialized_deep.cpp", "root_serialized_nested_plan.cpp"):
        validator.require_tokens("strict serialized member lookup", validator.read("src/serialized/" + path),
                                 ("FindDirectStreamerMember(",))
    for path in ("root_serialized_plan.cpp", "root_serialized_plan_layout.cpp"):
        validator.require_tokens("shared fixed streamer width", validator.read("src/serialized/" + path),
                                 ("FixedStreamerWidth(",))
    validator.require_tokens("branch proxy scoring", branch_resolver, (
        "idx_t best_score = 0;",
        "bool have_best = false;",
        "std::numeric_limits<idx_t>::max() - weight",
    ))
    physical_branch_start = branch_resolver.index("TBranch* FindPhysicalBranch(")
    physical_branch_end = branch_resolver.index("PhysicalBranchResolution ResolvePhysicalBranch(", physical_branch_start)
    physical_branch = branch_resolver[physical_branch_start:physical_branch_end]
    validator.require_tokens("physical branch score type", physical_branch, ("int best_score = -1;",))
    validator.reject_tokens("physical branch stale proxy state", physical_branch, (
        "idx_t best_score = 0;",
        "bool have_best = false;",
    ))
    object_context = validator.read("src/reader/root_object_context.cpp")
    validator.require_tokens("dictionary cleanup implementation signature", object_context, (
        "RootDictionaryCleanupMode ParseDictionaryCleanupMode(std::string mode, RootDictionaryCleanupMode automatic_mode)",
    ))
    if any(line.strip() == "ctionaryCleanupMode automatic_mode)" for line in object_context.splitlines()):
        validator.errors.append("truncated dictionary cleanup implementation")
    streamer_members = validator.read("src/reader/root_streamer_members.cpp")
    validator.require_tokens("streamer field traversal", streamer_members, (
        "if (!streamer)",
        "if (!elements)",
        "it->streamer->GetElementOffset(it->index)",
    ))
    validator.require_tokens("streamer field resolution", validator.read("src/reader/root_path_resolver.cpp"),
                             ("FindStreamerMember(", "match->MemoryOffset()", "RequireRelationTarget("))
    validator.require_tokens("physical relation contract", validator.read("src/direct/root_physical_bind_strategy.cpp"),
                             ("RequireRelationTarget(",))

    serialized_plan = validator.source_group(
        "src/serialized/root_serialized_plan.cpp",
        "src/serialized/root_serialized_branch_plan.cpp",
    )
    validator.reject_tokens("serialized plan arithmetic", serialized_plan, (
        "static_cast<size_t>(selected + 1)",
    ))
    validator.require_tokens("serialized plan arithmetic", serialized_plan, (
        "static_cast<size_t>(selected) + 1U",
    ))
    if serialized_plan.count("auto* children = branch_element->GetListOfBranches();") < 2:
        validator.errors.append("serialized projection helpers lost validated branch-element ownership")


def _check_index_versions(validator: ProjectValidator) -> None:
    """Keep control-plane and C++ index formats aligned."""
    checks = {
        "scripts/production/plan_chunks.py": f"INDEX_VERSION = {INDEX_VERSION}",
        "scripts/production/index_chunk.sh": f'plan.get("index_version") != {INDEX_VERSION}',
        "scripts/production/validate_chunks.py": f'plan.get("index_version") != {INDEX_VERSION}',
    }
    for relative, token in checks.items():
        if token not in validator.read(relative):
            validator.errors.append(f"index version mismatch in {relative}")
