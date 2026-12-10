"""Runtime pipeline and behavior-preservation checks."""

from __future__ import annotations

from validation.project_validator import ProjectValidator


def check_pipeline(validator: ProjectValidator) -> None:
    """Validate direct, indexed, serialized, and production contracts."""
    _check_semantic_reader(validator)
    _check_path_reader(validator)
    _check_direct_state_type_boundaries(validator)
    _check_execution_unit_dependencies(validator)
    _check_bootstrap_diagnostics(validator)
    validator.require_tokens("Boost.Locale configure regression", validator.read("build-iceberg.sh"), (
        '-DCMAKE_PROJECT_Boost_INCLUDE="$PROJECT_DIR/cmake/PatchBoostLocale.cmake"',
    ))
    validator.require_tokens("Boost.Locale header grouping", validator.read("cmake/PatchBoostLocale.cmake"), (
        'PROJECT_VERSION VERSION_EQUAL "1.88.0"', '/include/boost" PREFIX "headers"',
        'Unexpected Boost.Locale source grouping',
    ))
    _check_feature_groups(validator)
    _check_module_sizes(validator)
    _check_shared_pipeline(validator)
    _check_production(validator)


def _check_semantic_reader(validator: ProjectValidator) -> None:
    """Preserve object-level GetEntry and offset traversal."""
    semantic = validator.source_group(
        "include/root4duckdb/reader/*.hpp",
        "src/reader/*.cpp",
    )
    if "branch->GetEntry(static_cast<Long64_t>(entry))" in semantic:
        validator.errors.append("semantic access must not materialize a physical leaf/ancestor branch")
    validator.require_tokens("semantic reader", semantic, (
        "class PathResolver",
        "class OffsetValueReader",
        "class RootObjectContext",
        "class RootObjectReader",
        "class RootEntryReader",
        "RootDictionaryCleanupMode",
        "RootDictionaryCleanupMode::RETAIN",
        "tree->GetEntry(static_cast<Long64_t>(entry))",
        "ResolvePhysicalBranch",
    ))


def _check_path_reader(validator: ProjectValidator) -> None:
    """Preserve serialized-first decoding with semantic fallback."""
    path_reader = validator.source_group(
        "include/root4duckdb/reader/root_path_reader.hpp",
        "src/reader/root_path_reader.cpp",
        "include/root4duckdb/serialized/*.hpp",
        "src/serialized/*.cpp",
    )
    validator.require_tokens("shared path reader", path_reader, (
        "class RootPathReader",
        "RootPathReader::Resolve",
        "RootPathReader::StartSerialized",
        "RootPathReader::TryReadSerialized",
        "RootPathReader::ActivateFallback",
        "EqualDecodedValues",
        "OffsetValueReader::CollectTypedFlat",
    ))
    nested_codec = validator.read("src/serialized/root_serialized_nested_codec.cpp")
    validator.reject_tokens("standalone nested codec", nested_codec, (
        "root_serialized_reader.hpp",
        "root_headers.hpp",
        "TBufferFile",
        "SerializedReadPlan",
    ))
    nested_fixed = validator.read("src/serialized/root_serialized_nested_fixed.cpp")
    validator.require_tokens("ROOT-backed nested decoder", nested_fixed, (
        "DecodeSerializedNestedFixedColumn",
        "DecodeNestedMemberWise",
    ))
    section_reader = validator.read("include/root4duckdb/reader/root_compressed_sections.hpp")
    shared_cache = validator.read("src/serialized/root_serialized_basket_cache.cpp")
    standalone_reader = validator.read("src/serialized/root_serialized_reader.cpp")
    validator.require_tokens("sectionless shared-cache fast path", section_reader + shared_cache, (
        "HasMap() const noexcept",
        "if (!section_reader.HasMap())",
    ))
    decode_unit = validator.read("src/serialized/root_serialized_reader.cpp")
    validator.require_tokens("physical basket loader and section capture", validator.source_group(
        "src/reader/root_physical_basket.cpp",
        "src/serialized/root_serialized_basket_cache.cpp",
    ), (
        "RootPhysicalBasket::Load(",
        "R__unzip_header",
        "DecodeRootBlock(",
        "SerializedBasketCache::LoadBasket(",
        "physical_basket.Load(",
        "physical_basket.Sections().size() > 1",
        "SerializeRootCompressedSectionMap(physical_basket.Sections())",
    ))
    validator.reject_tokens("ROOT basket materialization in serialized readers", validator.source_group(
        "src/serialized/*.cpp",
    ), ("->GetBasket(", "->GetEntry(",))
    validator.require_tokens("compressed-section implementation split", validator.read(
        "src/reader/root_compressed_section_io.cpp"
    ), ("ReadRootPhysicalBytes(", "DecodeRootOtherCodec("))
    validator.require_tokens("compressed-section map ownership", validator.read(
        "src/reader/root_compressed_section_map.cpp"
    ), ("BuildRootCompressedSectionMap(", "SerializeRootCompressedSectionMap(", "DeserializeRootCompressedSectionMap("))
    validator.require_tokens("compressed-section reader ownership", validator.read(
        "src/reader/root_compressed_sections.cpp"
    ), ("RootCompressedSectionReader::Bind(", "RootCompressedSectionReader::EntrySlice("))
    compressed_reader = validator.read("src/reader/root_compressed_sections.cpp")
    validator.require_tokens("compressed-section IO boundary", compressed_reader, (
        "ReadRootPhysicalBytes(", "DecodeRootOtherCodec",
    ))
    validator.reject_tokens("compressed-section private IO leakage", compressed_reader, (
        "ReadFileRange(", "DecodeLegacyRootBlock",
    ))
    validator.require_tokens("exact compressed-section entry offsets", validator.source_group(
        "include/root4duckdb/reader/root_compressed_sections.hpp",
        "src/reader/root_compressed_section_map.cpp",
        "src/reader/root_compressed_sections.cpp",
    ), ("SECTION_VERSION = 2", "basket_data_end", "entry_offsets",
        "basket->GetEntryOffset()", "end_offset = sections[index].entry_offsets.front()"))
    validator.require_tokens("serialized decode hot-path colocation", decode_unit, (
        "SerializedBasketReader::EntrySlice(",
        "SerializedBasketReader::Decode(",
        "SerializedBasketReader::DecodeNestedProjectionEntry(",
        "SerializedBasketReader::DecodeFixedProjectionEntry(",
        "SerializedBasketReader::DecodeRootProjectionEntry(",
    ))

    codec_utils = validator.read("include/root4duckdb/serialized/root_serialized_codec_utils.hpp")
    validator.require_tokens("serialized codec documentation", codec_utils, (
        "/// Reads an unsigned big-endian 16-bit integer.",
        "/// Returns the serialized width of a supported primitive.",
        "/// Decodes one primitive into the common numeric representation.",
    ))


def _check_direct_state_type_boundaries(validator: ProjectValidator) -> None:
    """Keep forward-declared unique_ptr members safe and implementation-owned."""
    validator.require_tokens("direct local state lifecycle", validator.source_group(
        "include/root4duckdb/direct/root_scan_local_state.hpp",
        "src/direct/root_scan_local_state.cpp",
    ), ("RootScanLocalState();", "RootScanLocalState::RootScanLocalState() = default;",
        "~RootScanLocalState();", "RootScanLocalState::~RootScanLocalState() = default;"))
    validator.require_tokens("direct global state lifecycle", validator.source_group(
        "include/root4duckdb/direct/root_scan_global_state.hpp",
        "src/direct/root_scan_global_state.cpp",
    ), ("RootScanGlobalState();", "RootScanGlobalState::RootScanGlobalState() = default;",
        "~RootScanGlobalState() override;", "RootScanGlobalState::~RootScanGlobalState() = default;"))
    validator.require_tokens("direct explain scheduler dependency", validator.read(
        "src/direct/root_scan_explain.cpp"
    ), ('#include "root4duckdb/direct/root_direct_scheduler.hpp"', "global.file_scheduler->OpenedFiles()"))

def _check_execution_unit_dependencies(validator: ProjectValidator) -> None:
    """Require implementation units to include the contracts they dereference."""
    validator.require_tokens("dataset selection dependencies", validator.read(
        "src/dataset/root_dataset_selection.cpp"
    ), (
        '#include "root4duckdb/dataset/root_dataset_bind_data.hpp"',
        '#include "root4duckdb/dataset/root_dataset_local_state.hpp"',
        '#include "root4duckdb/dataset/root_path_predicates.hpp"',
        '#include "root4duckdb/reader/root_offset_value_reader.hpp"',
    ))
    validator.require_tokens("dataset file dependencies", validator.read(
        "src/dataset/root_dataset_file.cpp"
    ), (
        '#include "root4duckdb/dataset/root_dataset_bind_data.hpp"',
        '#include "root4duckdb/dataset/root_dataset_global_state.hpp"',
        '#include "root4duckdb/dataset/root_dataset_local_state.hpp"',
        '#include "root4duckdb/reader/root_branch_projection.hpp"',
        '#include "root4duckdb/reader/root_basket_prefetch.hpp"',
    ))
    validator.require_tokens("dataset materialization dependencies", validator.read(
        "src/dataset/root_dataset_materialization.cpp"
    ), (
        '#include "root4duckdb/dataset/root_dataset_bind_data.hpp"',
        '#include "root4duckdb/dataset/root_dataset_global_state.hpp"',
        "global.output_column_ids",
    ))
    validator.require_tokens("dataset binder dependencies", validator.read(
        "src/dataset/root_dataset_scan_binder.cpp"
    ), (
        '#include "root4duckdb/core/root_dictionary.hpp"',
        '#include "root4duckdb/core/root_entry_intervals.hpp"',
        "LoadRootDictionary(bind->dictionary)",
        "ParseEntrySelectionOptions(",
    ))
    validator.require_tokens("shared entry selection dependencies", validator.read(
        "src/core/root_entry_intervals.cpp"
    ), (
        "#include <fstream>",
        "#include <iterator>",
        "std::ifstream stream",
        "std::istreambuf_iterator<char>",
        "void ParseEntrySelectionOptions(",
    ))
    validator.reject_tokens("dataset binder must use shared entry selection", validator.read(
        "src/dataset/root_dataset_scan_binder.cpp"
    ), (
        "std::ifstream",
        "std::istreambuf_iterator",
    ))
    validator.require_tokens("dataset execution prefetch dependency", validator.read(
        "src/dataset/root_dataset_execution.cpp"
    ), (
        '#include "root4duckdb/reader/root_basket_prefetch.hpp"',
        "queue.StartEntries(begin, end, std::move(baskets));",
        "local.planned_prefetch_queue->AdvanceEntry(entry)",
    ))
    validator.require_tokens("dataset freshness stat dependency", validator.read(
        "src/dataset/root_dataset_task_planner.cpp"
    ), (
        "#include <sys/stat.h>",
        "struct stat current_stat{}",
        "::stat(root_uri.c_str(), &current_stat)",
    ))
    validator.require_tokens("join optimizer dependencies", validator.read(
        "src/join/root_join_optimizer.cpp"
    ), (
        '#include "root4duckdb/dataset/root_dataset_bind_data.hpp"',
        '#include "root4duckdb/reader/root_semantic_types.hpp"',
    ))

def _check_bootstrap_diagnostics(validator: ProjectValidator) -> None:
    """Keep bootstrap diagnostics free of fixed-size formatting buffers."""
    source = validator.read("src/core/root_bootstrap.c")
    validator.require_tokens("CI bootstrap version contract", validator.read(".github/workflows/LinuxDistribution.yml"), (
        'ROOT4DUCKDB_BUILD_VERSION=', '$(cat VERSION)', 'ROOT4DUCKDB_BUILD_DUCKDB_VERSION=',
    ))
    validator.require_tokens("CI physical fixture stdin and publication contract", validator.read(".github/workflows/LinuxDistribution.yml"), (
        'docker run --rm -i --env-file=docker_env.txt',
        'sh -s <<\'SH\'',
        'test -s "$RUNNER_TEMP/root4duckdb-iceberg-test/catalog.sqlite"',
        "index_threads:=1,update_mode:='replace'",
    ))
    validator.require_tokens("Community toolchain bootstrap version contract", validator.read("scripts/prepare-community-deps.sh"), (
        'ROOT4DUCKDB_BUILD_VERSION=', '$project_dir/VERSION', 'ROOT4DUCKDB_BUILD_DUCKDB_VERSION=',
    ))
    validator.require_tokens("bootstrap library trace", source, (
        "static void bootstrap_trace_library(",
        'bootstrap_trace_library("before dlopen", path);',
        'bootstrap_trace_library("after dlopen", path);',
    ))
    validator.reject_tokens("bootstrap fixed trace buffer", source, (
        "char stage[128];",
        'snprintf(stage, sizeof(stage), "before dlopen %s"',
        'snprintf(stage, sizeof(stage), "after dlopen %s"',
    ))

def _check_feature_groups(validator: ProjectValidator) -> None:
    """Check capabilities in their refactored compilation groups."""
    groups = {
        "direct scan": (
            validator.source_group("src/direct/*", "include/root4duckdb/direct/*.hpp", "src/read_root.cpp"),
            (
                "rootlake::RootDictionaryCleanupMode::FULL",
                "rootlake::ResolveRootPath",
                "rootlake::RootObjectReader",
                "rootlake::RootPathReader",
                "RootScanBinder",
                "RootScanExecutor",
                "dictionary_cleanup",
                "rootlake::ConfigureRootRelationScan(read_root)",
            ),
        ),
        "index pipeline": (
            validator.source_group("src/index/*", "include/root4duckdb/index/*.hpp", "src/root_build_index.cpp"),
            (
                "root_build_index",
                "manifest_fingerprint",
                "dictionary_fingerprint",
                "RootIndexFileBuilder",
                "RootIndexBinder",
                "RootIndexCoordinator",
                "RootIndexPublisher",
                "RootIndexResultWriter",
                "catalog_mode",
                "RootIndexMetadataWriter",
            ),
        ),
        "dataset scan": (
            validator.source_group("src/dataset/*", "include/root4duckdb/dataset/*.hpp", "src/read_root_dataset.cpp",
                                   "src/root_dataset_stats.cpp"),
            (
                "RootDatasetCatalog catalog",
                "DatasetScanBinder",
                "DatasetTaskPlanner",
                "DatasetScanExecutor",
                "RootObjectReader object_reader",
                "RootPathReader path_reader",
                "local.path_reader.BeginNumericEntry",
                "local.path_reader.ReadNumericPage",
                "root_dataset_stats",
                "entry_selection",
                "source_id",
                "entry_id",
                "metadata_count_only",
                "row_limit",
                "BuildFileTaskGroups",
                "Planning Time (us)",
            ),
        ),
    }
    for label, (source, tokens) in groups.items():
        validator.require_tokens(label, source, tokens)

    # Bounded object traversal must be wired into every consumer rather than
    # merely declared. Reject regressions to entry-sized staging buffers.
    validator.require_tokens("resumable ROOT object cursor", validator.source_group(
        "include/root4duckdb/reader/root_offset_cursor.hpp",
        "include/root4duckdb/reader/root_offset_value_reader.hpp",
        "src/reader/root_offset_cursor.cpp",
        "src/reader/root_offset_value_reader.cpp",
    ), (
        "class OffsetValueCursor final",
        "OffsetValueCursor::ReadPage",
        "OffsetValueCursor::Reset",
        "CursorPageSink",
        "sink.StartIndex(level, indices)",
    ))
    validator.require_tokens("direct ROOT cursor integration", validator.read(
        "src/direct/root_scan_cursor.cpp"
    ), (
        "ReadCursorPage",
        "lstate.cursor_entry_active",
        "lstate.path_readers",
    ))
    validator.require_tokens("dataset ROOT cursor integration", validator.read(
        "src/dataset/root_dataset_execution.cpp"
    ), (
        "local.path_reader.BeginNumericEntry",
        "local.path_reader.ReadNumericPage",
        "local.path_reader.EndNumericPage",
    ))
    validator.require_tokens("index ROOT cursor integration", validator.read(
        "src/index/root_index_builder.cpp"
    ), (
        "path.reader.BeginNumericEntry",
        "path.reader.ReadNumericPage",
        "path.reader.EndNumericPage",
    ))
    validator.require_tokens("serialized-first shared path ownership", validator.source_group(
        "include/root4duckdb/reader/root_path_reader.hpp",
        "src/reader/root_path_reader.cpp",
        "src/serialized/root_serialized_plan.cpp",
    ), (
        "RootPathReader::ReadObjectPage",
        "RootPathReader::BindObjectPath",
        "RootPathReader::BeginObjectEntry",
        "ConfigureNestedFixedProjection",
    ))
    validator.reject_tokens("deleted nested fixed opt-in", validator.read(
        "src/serialized/root_serialized_plan.cpp"
    ), ("ROOT4DUCKDB_NESTED_FIXED_OFFSET",))
    validator.require_tokens("DuckDB 2.0 predicate representation", validator.source_group(
        "src/index/root_filter.cpp", "src/direct/root_scan_state_factory.cpp",
        "include/root4duckdb/index/root_filter.hpp"
    ), ("TableFilterType::EXPRESSION_FILTER", "ExpressionClass::BOUND_CONSTANT"))
    partition = validator.read("include/root4duckdb/index/root_filter.tpp")
    validator.require_tokens("event-scoped filter partition", partition,
                             ("is_entry_scoped(column) ? entry_filters : element_filters",))
    validator.reject_tokens("event-scoped filter cannot depend on predicate shape", partition,
                            ("RootIsSimpleConstantComparisonFilter",))
    validator.reject_tokens("legacy filter type is not a DuckDB 2.0 scan predicate", validator.read(
        "src/direct/root_scan_state_factory.cpp"
    ), ("TableFilterType::LEGACY_CONSTANT_COMPARISON",))
    validator.require_tokens("entry-level direct ROOT filter partition", validator.source_group(
        "src/direct/root_scan_state_factory.cpp",
        "src/direct/root_scan_cached_mode.cpp",
        "include/root4duckdb/direct/root_scan_internal.hpp"
    ), ("rootlake::PartitionRootRowFilters", "entry_filters", "element_filters", "entry_filters_pass",
        "PassesCachedFilters(context, bind_data, gstate, lstate, entry, 0, true)"))

    scan_contract = validator.source_group(
        "include/root4duckdb/core/root_scan_contract.hpp",
        "src/core/root_scan_contract.cpp",
    )
    validator.require_tokens("shared ROOT scan registration", scan_contract, (
        "ConfigureRootRelationScan", "filter_pushdown = true", "filter_prune = true",
        "projection_pushdown = true", "OrderPreservationType::NO_ORDER",
    ))
    validator.require_tokens("indexed ROOT scan registration", validator.read("src/read_root_dataset.cpp"),
                             ("ConfigureRootRelationScan(read_root_dataset)",))
    validator.require_tokens("unified DuckDB memory admission", validator.source_group(
        "src/core/root_runtime_settings.cpp", "include/root4duckdb/core/root_runtime_settings.hpp"
    ), ("BufferManager::GetBufferManager(context)",
        "buffer_manager.GetMaxMemory()", "buffer_manager.GetUsedMemory()",
        "available_memory_bytes"))
    validator.reject_tokens("retired ROOT-specific memory limit", validator.source_group(
        "src/core/root_runtime_settings.cpp", "include/root4duckdb/core/root_runtime_settings.hpp"
    ), ("root_memory_limit",))
    validator.require_tokens("DuckDB-tracked dataset planner storage", validator.source_group(
        "include/root4duckdb/dataset/root_dataset_scan_types.hpp",
        "include/root4duckdb/dataset/root_dataset_global_state.hpp",
        "src/dataset/root_dataset_task_planner.cpp", "src/dataset/root_dataset_scan_state_factory.cpp",
        "src/dataset/root_dataset_scan_explain.cpp",
    ), ("ArenaAllocator planner_allocator", "std::vector<RootFilePlan> file_plans",
        "idx_t file_plan_idx = 0", "unsafe_arena_vector<RootBasketTask> tasks",
        "unsafe_arena_vector<RootFileTaskGroup> task_groups",
        "BufferManager::GetBufferManager(context).GetBufferAllocator()",
        "Planner Arena Bytes"))
    validator.require_tokens("path predicate target read deferral", validator.source_group(
        "src/dataset/root_dataset_task_planner.cpp", "src/dataset/root_dataset_file.cpp",
        "src/dataset/root_dataset_scan_executor.cpp", "src/dataset/root_dataset_execution.cpp",
        "src/dataset/root_dataset_selection.cpp",
    ), ("bind.path_predicates.empty()",
        "bind.path_predicates.empty() && local.path_reader.PhysicalBranch()",
        "predicate_values.clear()", "local.predicate_indices.clear()"))
    validator.reject_tokens("disabled dataset section reads", validator.source_group(
        "src/dataset/root_dataset_task_planner.cpp", "src/dataset/root_dataset_execution.cpp",
        "src/index/root_index_coordinator.cpp",
    ), ("section_read_candidate", "SetPhysicalSectionMap(", "capture_compression_sections = true"))
    predicate_selection = validator.read("src/dataset/root_entry_selection.cpp")
    validator.require_tokens("predicate metadata pruning before interval sorting", predicate_selection, (
        "PredicateMetadataMayMatch(", "NormalizeIntervals(entry.second)",
    ))
    validator.require_tokens("predicate candidate interval metric", validator.read(
        "src/dataset/root_dataset_scan_explain.cpp"
    ), ("Predicate Candidate Intervals",))
    validator.reject_tokens("predicate metadata global sort regression", predicate_selection, (
        "ORDER BY f.file_id, b.entry_begin",
    ))
    join_execute = validator.read("src/join/root_join_execute.cpp")
    validator.require_tokens("structural join compact file-plan integration", validator.source_group(
        "src/join/root_join_execute.cpp", "src/join/root_join_task_planner.cpp",
    ), (
        "DatasetGlobalState left(allocator)", "DatasetGlobalState right(allocator)",
        "left_file_plans", "right_file_plans", "file_plan_idx",
        "local.source_id", "local.event_base",
    ))
    validator.reject_tokens("structural join stale basket file identity", join_execute, (
        "task.left.file_id", "task.right.file_id", "task.left.root_uri", "task.right.root_uri",
        "task.left.tree_name", "task.right.tree_name", "task.left.schema_id", "task.right.schema_id",
        "task.left.event_base", "task.right.event_base",
    ))
    validator.require_tokens("canonical ROOT filter evaluation", validator.source_group(
        "include/root4duckdb/index/root_filter.hpp",
        "src/direct/root_scan_cached_mode.cpp",
        "src/dataset/root_dataset_filters.cpp",
    ), ("PartitionRootRowFilters", "EvaluateRootRowFilters"))
    validator.require_tokens("local ROOT event coordinates", validator.source_group(
        "src/dataset/root_dataset_task_planner.cpp", "src/dataset/root_dataset_execution.cpp",
    ), ("global.local_entry_range", "PassesDatasetEntryFilters", "global.event_lower"))
    validator.require_tokens("indexed entry filter declaration dependency",
                             validator.read("src/dataset/root_dataset_execution.cpp"),
                             ('#include "root4duckdb/dataset/root_dataset_filters.hpp"',
                              '#include "root4duckdb/dataset/root_path_predicates.hpp"'))
    validator.require_tokens("dataset metadata predicate declaration dependency",
                             validator.source_group("src/dataset/root_dataset_task_planner.cpp",
                                                    "src/dataset/root_entry_selection.cpp"),
                             ('#include "root4duckdb/dataset/root_dataset_predicates.hpp"',))
    validator.reject_tokens("per-task ROOT TTreeCache range reconfiguration",
        validator.source_group("src/dataset/root_dataset_scan_executor.cpp",
                               "src/dataset/root_dataset_execution.cpp"), ("SetCacheEntryRange(",))
    validator.require_tokens("ROOT TTree cache on/off tuple regression",
        validator.read("scripts/run-integration-test.sh"),
        ("tree-cache-parity.sql", "tree-no-cache-parity.csv", "tree-cache-parity.csv"))
    for consumer in ("src/direct/root_scan_file_manager.cpp", "src/dataset/root_dataset_file.cpp",
                     "src/index/root_index_builder.cpp"):
        validator.require_tokens("shared serialized TBasket cache binding: " + consumer,
                                 validator.read(consumer), ("AttachSharedBasketCache(",))
    validator.require_tokens("shared numeric object-page reuse and exact tuple regression",
        validator.source_group("src/reader/root_path_reader.cpp", "scripts/run-integration-test.sh"),
        ("numeric_page", "values.swap(page.numbers)", "OBJECT_NUMERIC_PAGE_PARITY"))
    validator.require_tokens("direct one-column shared fixed-member numeric pager",
        validator.source_group("src/direct/root_scan_executor.cpp", "src/direct/root_scan_cache.cpp",
                               "src/direct/root_scan_cursor.cpp", "src/direct/root_scan_explain.cpp"),
        ("BeginNumericEntry(", "ReadNumericPage(STANDARD_VECTOR_SIZE",
         "RootNumericEntryRoute::SERIALIZED_PAGE", "Serialized Page Calls"))
    validator.require_tokens("direct shared pager integration acceptance",
        validator.read("scripts/run-integration-test.sh"),
        ("DIRECT_PAGED_CALLS", "DIRECT_PAGED_OBJECT", "direct single-field FIXED_MEMBER"))
    validator.require_tokens("direct synchronized multi-column page alignment and deterministic fallback",
        validator.source_group("include/root4duckdb/direct/root_scan_local_state.hpp",
                               "src/direct/root_scan_cursor.cpp", "src/direct/root_scan_cache.cpp",
                               "src/direct/root_scan_cached_mode.cpp", "src/direct/root_scan_explain.cpp"),
        ("multi_numeric_page_state_indices", "state.indices != reference->flat_indices",
         "multi_numeric_shape_mismatch", "EndEntryCursors(lstate)",
         "Serialized Multi-Column Pages"))
    validator.require_tokens("multi-column 4099-row exact tuple and page count regression",
        validator.read("scripts/run-integration-test.sh"),
        ("DIRECT_MULTI_PAGED_PARITY", "DIRECT_MULTI_PAGES",
         "direct two-column ROOT relation streams 4099 exact indexed tuples"))
    for path in ("src/direct/root_scan_executor.cpp", "src/direct/root_scan_cache.cpp",
                 "src/direct/root_scan_cursor.cpp", "src/direct/root_scan_cached_mode.cpp", "src/direct/root_scan_primitive_tree_mode.cpp",
                 "src/direct/root_scan_special_modes.cpp",
                 "src/direct/root_describe.cpp", "src/dataset/root_dataset_scan_executor.cpp",
                 "src/dataset/root_dataset_execution.cpp", "src/root_build_index.cpp",
                 "src/read_root_dataset.cpp", "src/iceberg/root_iceberg_catalog.cpp"):
        validator.reject_tokens("deprecated DuckDB DataChunk cardinality: " + path,
                                validator.read(path), (".SetCardinality(",))
    validator.reject_tokens("incorrect global pushdown of file-local entry_id",
        validator.read("src/dataset/root_dataset_task_planner.cpp"),
        ("MergeEventRangeIntoGlobal(global, ExtractRootUnsignedRange(*entry_filter))",
         'ZonemapClause(*entry_filter, "f.event_base"',
         'ZonemapClause(*entry_filter, "f.event_base + b.entry_begin"'))
    validator.reject_tokens("obsolete unpaged index reader",
        validator.read("src/index/root_index_builder.cpp"),
        ("path.reader.TryReadSerialized(", "paths_per_branch["))
    validator.require_tokens("atomic index segment publication and digests",
        validator.read("src/index/root_index_metadata.cpp"),
        ("pending", "fs::rename(pending, committed)", "checkpoint.json",
         "FileContentFingerprint"))
    validator.require_tokens("index segment compaction",
        validator.read("src/index/root_index_compaction.cpp"),
        ('"segment-*"', "read_parquet(", "union_by_name=true", "fs::rename(pending, final)"))
    validator.require_tokens("crash-safe checkpoint restoration and catalog lock",
        validator.source_group("src/index/root_index_coordinator.cpp", "src/index/root_index_recovery.cpp"),
        ("RootIndexBuildLock", "FindRootIndexResumeCandidate", "RestoreCheckpoints",
         "QuarantineIncompleteCheckpoint", "FileContentFingerprint(filename.string())",
         "ROOT4DUCKDB_TEST_FAIL_AFTER_INDEX"))
    validator.require_tokens("explicit index resume SQL option",
        validator.source_group("src/root_build_index.cpp", "src/index/root_index_binder.cpp"),
        ('options.Add("resume", LogicalType::BOOLEAN)', 'result->resume ='))
    validator.require_tokens("interrupted index snapshot regression",
        validator.read("scripts/run-integration-test.sh"),
        ("ROOT4DUCKDB_TEST_FAIL_AFTER_INDEX=1", "resume := true",
         "recovered validated Parquet checkpoint", "index checkpoint resumed"))
    validator.require_tokens("production chunk checkpoint preservation",
        validator.read("scripts/production/index_chunk.sh"),
        ('resume:=true', 'candidate/"chunk.json"', 'item.rename(target)'))

    validator.require_tokens("direct cached virtual indexes for projections and filters", validator.source_group(
        "src/direct/root_scan_cached_mode.cpp", "include/root4duckdb/direct/root_scan_internal.hpp"
    ), ("cached_index_sources", "resolve_index(binding.column_id)",
        "FindCachedIndexSource(bind_data, lstate, col_idx, elem_idx)"))
    validator.reject_tokens("legacy per-row virtual index search", validator.read(
        "src/direct/root_scan_cached_mode.cpp"
    ), ("std::string search = col.name;", "for (idx_t cand = 0; cand < bind_data.columns.size(); ++cand)"))
    validator.reject_tokens("retired unused direct entry parameters", validator.read(
        "src/direct/root_scan_cache.cpp"
    ), ("(void)output;", "(void)out_count;", "ReadAndCacheEntry(bind_data, gstate, lstate, output"))
    validator.reject_tokens("deleted duplicated direct cursors", validator.source_group(
        "src/direct/*", "include/root4duckdb/direct/*.hpp"
    ), ("object_cursors", "serialized.path_reader"))
    validator.reject_tokens("deleted dataset cursor", validator.source_group(
        "src/dataset/*", "include/root4duckdb/dataset/*.hpp"
    ), ("local.object_cursor",))
    validator.reject_tokens("removed direct leaf strategy", validator.source_group(
        "src/direct/*", "include/root4duckdb/direct/*.hpp", "src/read_root.cpp"
    ), (
        "RootDirectBranchScanMode", "IsDirectBranchMode", "SelectDirectBranchMode",
        "ProcessDirectBranch", "PassesDirectBranchFilters", "direct_leaf",
    ))
    validator.reject_tokens("removed numeric object sinks", validator.source_group(
        "src/reader/*", "include/root4duckdb/reader/*.hpp"
    ), ("NumericOnlySink", "FlatNumericSink", "OffsetValueReader::CollectFlat",
        "OffsetValueReader::CollectValues", "FallbackRecorded()"))
    validator.require_tokens("executed nested fixed decoder counters", validator.source_group(
        "src/serialized/root_serialized_reader.cpp",
        "src/direct/root_scan_executor.cpp",
        "src/direct/root_scan_serialized_result.cpp",
        "src/direct/root_scan_explain.cpp",
        "src/dataset/root_dataset_scan_executor.cpp",
        "src/dataset/root_dataset_execution.cpp",
        "src/dataset/root_dataset_scan_explain.cpp",
    ), (
        "nested_fixed_direct_entries", "nested_fixed_scratch_entries",
        "Nested Fixed Direct Entries", "Nested Fixed Scratch Entries",
    ))
    validator.require_tokens("no implicit nested ROOT joins", validator.source_group(
        "src/reader/root_path_resolver.cpp", "src/direct/root_scan_cache.cpp"
    ), (
        "IndexSignature(child_levels) == target_signature",
        "result.flat_indices != sibling->flat_indices",
    ))
    validator.require_tokens("unified indexed numeric entry start", validator.source_group(
        "src/reader/root_path_reader.cpp", "include/root4duckdb/reader/root_path_reader.hpp",
        "src/dataset/root_dataset_scan_executor.cpp", "src/dataset/root_dataset_execution.cpp"
    ), ("RootNumericEntryStartResult", "BeginNumericEntry", "RootNumericEntryRoute",
        "cannot begin another ROOT entry with unread numeric pages", "page.HasIndexShape(index_depth)"))
    validator.reject_tokens("dataset bypasses unified entry routing", validator.read(
        "src/dataset/root_dataset_execution.cpp"
    ), ("local.path_reader.BeginSerializedPage(", "local.path_reader.BeginObjectEntry(",
        "local.path_reader.TryReadSerialized(entry, object_entry, local.typed_values"))
    validator.require_tokens("serialized page cursor", validator.source_group(
        "src/serialized/*", "include/root4duckdb/serialized/*.hpp",
        "src/reader/root_path_reader.cpp", "src/dataset/root_dataset_scan_executor.cpp",
        "src/dataset/root_dataset_execution.cpp", "src/dataset/root_dataset_scan_explain.cpp"
    ), (
        "SerializedVectorPageCursor", "BeginSerializedPage",
        "ReadNumericPage", "HasNumericPage", "EndNumericPage", "Serialized Page Calls",
    ))
    validator.reject_tokens("retired serialized-only page API", validator.source_group(
        "src/reader/*", "include/root4duckdb/reader/*.hpp", "src/dataset/*"
    ), ("ReadSerializedPage", "HasSerializedPage", "EndSerializedPage"))
    validator.require_tokens("semantic relation and physical branch identities", validator.source_group(
        "src/direct/*", "include/root4duckdb/direct/*.hpp"
    ), ("projected_relation_columns", "root_class_name", "primitive_branch_name",
        "serialized_basket_caches", "result.flat_indices != sibling->flat_indices"))
    validator.reject_tokens("retired physical branch relation grouping", validator.source_group(
        "src/direct/*", "include/root4duckdb/direct/*.hpp"
    ), ("projected_branch_columns", "std::string branch_name;"))
    validator.require_tokens("paged fixed-member integration", validator.read(
        "scripts/run-integration-test.sh"
    ), ("serialized-fixed-pager.sql", "raw_max_values_per_entry := 1"))

    validator.require_tokens("integration uses the shared runtime launcher", validator.read(
        "scripts/run-integration-test.sh"
    ), ('DUCKDB_BIN="${DUCKDB_BIN:-$PROJECT_DIR/run-duckdb.sh}"',))
    validator.reject_tokens("integration must not discover arbitrary DuckDB binaries", validator.read(
        "scripts/run-integration-test.sh"
    ), ("DISCOVERED_DUCKDB",))
    validator.require_tokens("physical decoder and strict sibling regressions", validator.read(
        "scripts/run-integration-test.sh"
    ), ("SERIALIZED.NESTED_FIXED_OFFSET", "serialized-siblings.sql",
        "serialized=2, object_fallback=0"))

    validator.require_tokens("shared primitive type-safe conversion", validator.source_group(
        "include/root4duckdb/reader/root_primitive_value.hpp",
        "src/reader/root_primitive_value.cpp",
        "src/reader/root_numeric_writer.cpp",
        "src/dataset/root_dataset_scan_executor.cpp",
        "src/dataset/root_dataset_materialization.cpp"
    ), ("AsInteger()", "AsFloat()", "std::isfinite(value)",
        "value.AsInteger<int8_t>()", "value.AsFloat()", "WriteNumericValue("))
    validator.reject_tokens("duplicated dataset primitive narrowing policy", validator.read(
        "src/dataset/root_dataset_materialization.cpp"
    ), ("CheckedDatasetInteger",))
    validator.reject_tokens("unchecked dataset float-to-integer casts", validator.read(
        "src/dataset/root_dataset_materialization.cpp"
    ), ("static_cast<int8_t>(value)", "static_cast<uint8_t>(value)",
        "static_cast<int16_t>(value)", "static_cast<uint16_t>(value)",
        "static_cast<int32_t>(value)", "static_cast<uint32_t>(value)",
        "static_cast<int64_t>(value)", "static_cast<uint64_t>(value)"))
    validator.require_tokens("unaligned-safe ROOT object scalar loads", validator.read(
        "src/reader/root_primitive_memory.cpp"
    ), ("LoadRootPrimitive", "std::memcpy(&value, pointer, sizeof(value))", "ReadPrimitiveValue"))
    validator.reject_tokens("runtime object traversal must use resolved type metadata", validator.read(
        "src/reader/root_offset_value_reader.cpp"
    ), ("TrimType(", "ExtractInnerType(", "PrimitiveTypeSize(", "IsPrimitiveType(", "IsStringType(",
        "IsContiguousVectorType(", "IsPointerType("))
    validator.require_tokens("resolved memory access parity regression", validator.read(
        "scripts/run-integration-test.sh"
    ), ("resolved-memory-access.sql", "ROOT4DUCKDB_DISABLE_CONTIGUOUS_VECTOR", "resolved-memory-access-1.out"))
    validator.reject_tokens("ROOT object scalar type punning", validator.read(
        "src/reader/root_primitive_memory.cpp"
    ), ("reinterpret_cast<int64_t*>(pointer)", "reinterpret_cast<uint64_t*>(pointer)",
        "reinterpret_cast<double*>(pointer)", "reinterpret_cast<bool*>(pointer)"))
    validator.reject_tokens("primitive transport depends on semantic or DuckDB layers", validator.read(
        "src/reader/root_primitive_value.cpp"
    ), ("root_semantic_types.hpp", "NotImplementedException", "InternalException", "LogicalTypeId"))
    validator.require_tokens("standalone primitive transport regression", validator.read(
        "scripts/test-serialized-codec.sh"
    ), ("src/reader/root_primitive_value.cpp", "-I\"$PROJECT_DIR/include\""))
    validator.require_tokens("canonical ROOT path regression", validator.source_group(
        "include/root4duckdb/reader/root_path.hpp", "src/reader/root_path.cpp",
        "test/root_path_test.cpp", "scripts/test-serialized-codec.sh"
    ), ("class RootPath final", "events/Event/tracks", "events.RootClass() != \"events\"", "root_path_test"))
    validator.require_tokens("split reader direct dependencies", validator.source_group(
        "src/serialized/root_serialized_nested_plan.cpp",
        "src/serialized/root_serialized_branch_plan.cpp",
        "src/serialized/root_serialized_deep.cpp",
        "src/serialized/root_serialized_plan.cpp",
        "src/reader/root_path_reader.cpp",
    ), (
        '#include "root4duckdb/reader/root_offset_types.hpp"',
        '#include "root4duckdb/reader/root_offset_value_reader.hpp"',
        '#include "root4duckdb/core/root_text.hpp"',
        "validation_reader.Bind(*validation_file",
    ))
    validator.reject_tokens("retired pointer bind after reference API", validator.read(
        "src/reader/root_path_reader.cpp"
    ), ("validation_reader.Bind(validation_file.get()",))
    validator.require_tokens("direct object reader reference bind", validator.read(
        "src/direct/root_scan_file_manager.cpp"
    ), ("reader.Bind(*file, \"\", root_class_name",))
    validator.reject_tokens("direct object reader pointer bind", validator.read(
        "src/direct/root_scan_file_manager.cpp"
    ), ("reader.Bind(file, \"\", root_class_name",))
    validator.reject_tokens("legacy ROOT path alias", validator.read(
        "src/reader/root_semantic_types.cpp"
    ), ('rfind("events/"', "erase(0, 8)", "std::stringstream stream(path)"))
    validator.require_tokens("standalone physical basket source closure", validator.read(
        "scripts/test-serialized-codec.sh"
    ), (
        "src/reader/root_block_decoder.cpp",
        "src/reader/root_compressed_section_io.cpp",
        "src/reader/root_compressed_section_map.cpp",
        "src/reader/root_compressed_sections.cpp",
        "src/reader/root_physical_basket.cpp",
        "test/root_physical_basket_test.cpp",
    ))
    compression_sources = validator.source_group(
        "include/root4duckdb/reader/root_block_decoder.hpp",
        "src/reader/root_block_decoder.cpp",
        "src/reader/root_compressed_section_io.cpp",
        "src/reader/root_compressed_section_map.cpp",
        "src/reader/root_physical_basket.cpp",
        "test/root_block_decoder_test.cpp",
    )
    validator.require_tokens("portable ROOT compression ABI", compression_sources, (
        "inline constexpr size_t ROOT_ZIP_HEADER_SIZE = 9",
        "using RootLegacyDecode = bool (*)(uint8_t*",
        "static_assert(ROOT_ZIP_HEADER_SIZE == 9)",
    ))
    validator.reject_tokens("ROOT private compression API dependency", compression_sources, (
        "ROOT::Internal::kZipHeaderSize",
        "const_cast<",
    ))
    validator.require_tokens("portable nested signed count check", validator.read(
        "src/serialized/root_serialized_nested_codec.cpp"
    ), ("encoded_count > static_cast<uint32_t>(std::numeric_limits<int32_t>::max())",))
    validator.reject_tokens("implementation-dependent nested count narrowing", validator.read(
        "src/serialized/root_serialized_nested_codec.cpp"
    ), ("static_cast<int32_t>(encoded_count)",))
    validator.require_tokens("direct schema index dependency", validator.read(
        "src/direct/root_scan_schema_builder.cpp"
    ), ('#include "root4duckdb/reader/root_offset_types.hpp"', "rootlake::IndexSignature(column.levels)"))
    for relative in (
        "src/index/root_index_path_plan.cpp",
        "src/dataset/root_dataset_catalog.cpp",
        "src/reader/root_path_resolver.cpp",
    ):
        source = validator.read(relative)
        if "IndexSignature(" in source or "IndexDepth(" in source:
            validator.require_tokens("direct index API dependency: " + relative, source, (
                '#include "root4duckdb/reader/root_offset_types.hpp"',
            ))
    validator.require_tokens("CERT-safe serialized leaf bounds and scratch", validator.read(
        "src/serialized/root_serialized_leaf_reader.cpp"
    ), (
        "serialized_codec::PrimitiveWidth",
        "serialized_codec::PrimitiveDecoder::DecodeRange",
        "count > max_values_per_entry",
        "count > flat_indices.max_size() / plan.index_depth",
        "EnsureScratch(count, plan, max_values_per_entry, failure_reason)",
        "entry_size > static_cast<size_t>(std::numeric_limits<Int_t>::max())",
        "std::memcpy",
        "primitive branch indices exceed addressable capacity",
        "packed leaf skip exceeds ROOT buffer limits",
        "static_cast<uint64_t>(current_offset) + wire_width",
    ))
    validator.reject_tokens("retired split leaf type-punned scratch", validator.read(
        "src/serialized/root_serialized_leaf_reader.cpp"
    ), ("reinterpret_cast<const bool*>(scratch)", "reinterpret_cast<const int64_t*>(scratch)",
        "reinterpret_cast<const double*>(scratch)", "object_count = static_cast<int>(counted);"))
    validator.require_tokens("overflow-safe scratch rounding", validator.read(
        "src/serialized/root_serialized_leaf_reader.cpp"
    ), ("byte_count / alignment + (byte_count % alignment != 0)",))
    validator.require_tokens("serialized overflow sentinel", validator.read(
        "src/serialized/root_serialized_deep.cpp"
    ), (
        "sentinel_limit",
        "values.size() > max_values_per_entry",
    ))
    validator.require_tokens("cursor integration regression", validator.read(
        "scripts/run-integration-test.sh"
    ), (
        "cursor-regression.sql",
        "ROOT cursor regression: 99/100/101",
    ))

    # Direct scans own dictionary-created objects. Do not silently restore
    # the former RETAIN default, which leaked one object per reader lifetime.
    direct_bind = validator.read("src/direct/root_scan_binder.cpp")
    validator.require_tokens("direct ROOT object ownership", direct_bind, (
        "bind_data->root_access.dictionary_cleanup_mode = rootlake::RootDictionaryCleanupMode::FULL;",
    ))
    validator.require_tokens("direct bind strategy pipeline", validator.source_group(
        "include/root4duckdb/direct/root_bind_strategy.hpp",
        "include/root4duckdb/direct/root_file_inspect_context.hpp",
        "src/direct/root_file_inspect_context.cpp",
        "src/direct/root_scan_binder.cpp",
        "src/direct/root_browse_bind_strategy.cpp",
        "src/direct/root_histogram_bind_strategy.cpp",
        "src/direct/root_physical_bind_strategy.cpp",
        "src/direct/root_semantic_bind_strategy.cpp",
        "src/direct/root_missing_bind_strategy.cpp",
    ), (
        "virtual ~IRootBindStrategy() noexcept = default",
        "std::unique_ptr<TFile> file_",
        "std::optional<std::reference_wrapper<TObject>> exact_object_",
        "std::optional<std::reference_wrapper<TTree>> default_tree_",
        "TFile& RootFileInspectContext::File() const noexcept",
        "const IRootBindStrategy* strategies[]",
        "RootBrowseBindStrategy",
        "RootHistogramBindStrategy",
        "RootPhysicalBindStrategy",
        "RootSemanticBindStrategy",
        "RootMissingBindStrategy",
    ))
    validator.reject_tokens("retired parallel direct bind paths", direct_bind, (
        "BindSemanticPath(", "BindPrimitiveCompatibility(", "BindRootBrowse(",
        "BindRequestedPath(", "OpenRepresentativeFile(", "TryBindRootHistogram(",
    ))
    validator.reject_tokens("nullable bind-phase ROOT file API", validator.source_group(
        "include/root4duckdb/direct/root_file_inspect_context.hpp",
        "include/root4duckdb/reader/root_branch_resolver.hpp",
        "include/root4duckdb/reader/root_object_reader.hpp",
    ), ("FindTree(TFile*", "FindObjectBranch(TTree*", "void Bind(TFile*"))
    validator.require_tokens("histogram binding ownership", validator.source_group(
        "include/root4duckdb/histogram/root_histogram_binder.hpp",
        "src/histogram/root_histogram_binder.cpp",
    ), ("class RootHistogramBinder final", "const RootPath& requested_path", "requested_path.ObjectKey()"))
    validator.require_tokens("histogram materialization ownership", validator.source_group(
        "include/root4duckdb/histogram/root_histogram_materializer.hpp",
        "src/histogram/root_histogram_materializer.cpp",
    ), ("class RootHistogramMaterializer final", "RootHistogramMaterializer::MaterializeRow(",
        "RootHistogramMaterializer::WriteActual("))
    validator.reject_tokens("duplicated histogram path normalization", validator.source_group(
        "src/histogram/*", "include/root4duckdb/histogram/*.hpp"
    ), ("NormalizeObjectPath(", "TryBindRootHistogram(", "MaterializeRootHistogramRow(", "WriteRootHistogramActual("))
    if "dictionary_loaded ? rootlake::RootDictionaryCleanupMode::RETAIN" in direct_bind:
        validator.errors.append("direct scan must reclaim dictionary-created ROOT objects")

    file_checks = {
        "src/core/root_debug.cpp": ("ROOT4DUCKDB_DEBUG", "ROOT4DUCKDB_DEBUG_VERBOSE"),
        "src/serialized/root_serialized_plan.cpp": ("BuildSerializedReadPlan",),
        "src/serialized/root_reader_mode.cpp": ("ParseRootReaderMode", "RootReaderModeName", "WarnRootFallbackOnce"),
        "src/serialized/root_serialized_reader.cpp": (
            "SerializedBasketReader::Decode", "SERIALIZED.DECODE_FAILURE",
            "shared_basket_cache->EntrySlice",
        ),
        "src/serialized/root_serialized_codec.cpp": ("DecodeSerializedVectorEntry", "EqualDecodedValues"),
        "src/serialized/root_serialized_nested_codec.cpp": ("DecodeSerializedNestedPrimitiveVectorColumn",),
        "src/index/root_index_builder.cpp": (
            "ResolveRootPath(",
            "RootObjectReader object_reader",
            "RootEntryReader object_entry",
            "path.reader.BeginNumericEntry",
            "path.reader.ReadNumericPage",
            "path.reader.EndNumericPage",
        ),
        "src/dataset/root_dataset_scan_executor.cpp": ("DatasetScanExecutor::Progress",),
        "src/dataset/root_dataset_scan_explain.cpp": (
            "DatasetScanExplain::Bound", "DatasetScanExplain::Running",
            "Serialized Page Calls", "Nested Fixed Direct Entries", "Nested Fixed Scratch Entries",
        ),
        "src/dataset/root_dataset_catalog.cpp": (
            "RootDatasetCatalog::ResolveSources",
            "RootDatasetCatalog::LoadSchemas",
            "RootDatasetCatalog::LoadPathSchemas",
            "LoadAccessPlan",
        ),
        "src/index/root_bloom_codec.cpp": ("CanonicalDoubleHash", "Mix64", "SetBloomBits"),
        "src/index/root_bloom_builder.cpp": ("false_positive_rate", "SerializeAndRelease", "BLOOM_VERSION"),
        "src/index/root_bloom_filter.cpp": ("MayContain", "ReadUInt64", "BLOOM_VERSION"),
        "src/index/root_filter.cpp": ("RootFilterEvaluator", "ExtractRootUnsignedRange"),
        "src/index/root_index_metadata.cpp": ("CREATE TEMP TABLE", "FORMAT PARQUET", "DROP TABLE root_index_files"),
        "src/index/root_index_compaction.cpp": ("read_parquet(", "union_by_name=true", "FORMAT PARQUET"),
        "setup-source-tree.sh": (
            '"$GIT_BIN" -C "$path" fetch',
            'DUCKDB_COMMIT="d54cbbe3df17e8e5ce68312f483b4155836112aa"',
            'CI_TOOLS_COMMIT="b8d325c37e82160886579880707493bd358c0e62"',
        ),
    }
    validator.require_tokens("index path planning", validator.source_group(
        "include/root4duckdb/index/root_index_path_plan.hpp",
        "src/index/root_index_path_plan.cpp",
    ), ("RootPathReader reader", "PrepareRootIndexPath(", "RootIndexBasketAccumulator"))

    for relative, tokens in file_checks.items():
        validator.require_tokens(relative, validator.read(relative), tokens)


def _check_module_sizes(validator: ProjectValidator) -> None:
    """Keep facades thin and implementation stages reviewable."""
    limits = {
        "src/read_root.cpp": 300,
        "src/read_root_dataset.cpp": 300,
        "src/root_build_index.cpp": 300,
        "src/histogram/root_histogram_binder.cpp": 300,
        "src/direct/root_scan_binder.cpp": 300,
    }
    for relative, limit in limits.items():
        lines = len(validator.read(relative).splitlines())
        if lines > limit:
            validator.errors.append(f"registration facade exceeds {limit} lines ({lines}): {relative}")

    for source in (validator.root / "src").rglob("*.cpp"):
        lines = len(source.read_text().splitlines())
        if lines > 800:
            relative = source.relative_to(validator.root)
            validator.errors.append(
                f"compilation unit exceeds the pipeline-stage limit ({lines} lines): {relative}"
            )


def _check_shared_pipeline(validator: ProjectValidator) -> None:
    """Reject duplicated reader orchestration and obsolete staging."""
    direct = validator.source_group("src/direct/*", "include/root4duckdb/direct/*.hpp", "src/read_root.cpp")
    validator.reject_tokens("direct scan", direct, ("class PathResolver", "class ObjectReader", "class ObjectContext"))
    validator.require_tokens("direct serialized-first contract", direct, (
        "rootlake::RootObjectReader",
        "rootlake::RootPathReader",
        "lstate.path_readers[serialized.column_id].TryReadSerialized",
        "lstate.path_readers[serialized.column_id].SerializedActive",
        "serialized_columns",
    ))

    consumers = {
        "direct scan": direct,
        "index builder": validator.source_group("src/index/root_index_builder.cpp",
                                                "include/root4duckdb/index/root_index_path_plan.hpp",
                                                "src/index/root_index_path_plan.cpp"),
        "dataset scan": validator.source_group(
            "src/dataset/*", "include/root4duckdb/dataset/*.hpp", "src/read_root_dataset.cpp"
        ),
    }
    for label, source in consumers.items():
        if "RootPathReader" not in source:
            validator.errors.append(f"shared ROOT path reader is not used by {label}")
        if "SerializedBasketReader" in source:
            validator.errors.append(f"duplicated serialized reader orchestration remains in {label}")

    validator.reject_tokens("index-owned shared scalar actual", validator.source_group(
        "src/index/*", "include/root4duckdb/index/*.hpp"
    ), ('root4duckdb/index/root_scalar_actual.hpp',))
    validator.reject_tokens("index registration facade", validator.read("src/root_build_index.cpp"), (
        "CsvWriters",
        "ConvertCsvToParquet",
        "root_baskets.csv",
    ))
    all_sources = validator.source_group("src/**/*")
    validator.reject_tokens("source tree", all_sources, ("create_meta", "root_meta.hpp", "root_meta_generator.cpp"))


def _check_production(validator: ProjectValidator) -> None:
    """Preserve production sizing, catalog, and integration gates."""
    production = validator.read("scripts/production/pipeline_config.py") + validator.read(
        "scripts/production/plan_chunks.py"
    )
    validator.reject_tokens("production defaults", production, (
        "30_000_000_000",
        "24_000_000_000",
        '"max_files": 8',
    ))
    if "catalog_mode:='external'" not in validator.read("scripts/production/index_chunk.sh"):
        validator.errors.append("production worker does not use explicit external catalog staging")

    build_script = validator.read("build-root4duckdb.sh")
    validator.require_tokens("bootstrap build smoke test", build_script, (
        "Unexpected direct ROOT/Iceberg dependency",
        "ROOT extension: 5/5 public functions registered",
        '"$DUCKDB_BIN" -unsigned -bail -cmd',
    ))
    validator.require_tokens("ROOT fixture uses selected native executable", build_script, (
        'root_bin="$("$ROOT_CONFIG_REAL" --bindir)/root"',
        '"$root_bin" -l -b -q',
        '[[ ! -s "$smoke_dir/test.root" ]]',
    ))
    integration_script = validator.read("scripts/run-integration-test.sh")
    prerequisite_call = "check_test_prerequisites"
    for label, script, boundary in (
        ("build", build_script, 'scripts/build-root-zlib-ng.sh'),
        ("integration", integration_script, 'scripts/test-root-dictionary-diagnostics.sh'),
    ):
        validator.require_tokens(label + " test prerequisites", script, (
            'scripts/lib/test-prerequisites.sh', prerequisite_call,
        ))
        if prerequisite_call in script and boundary in script and script.index(prerequisite_call) > script.index(boundary):
            validator.errors.append(label + " test prerequisites must run before expensive work")
    validator.require_tokens("Iceberg Python dependency contract", validator.read("scripts/lib/test-prerequisites.sh"), (
        "ROOT4DUCKDB_TEST_PYTHON", "ROOT4DUCKDB_TEST_PYTHONPATH",
        "pyiceberg[pyarrow]==0.10.0", "import pyarrow, pyiceberg",
    ))
    validator.reject_tokens("obsolete shared Iceberg host requirement", build_script, (
        "Bundled DuckDB is not linked to",
    ))

    validator.require_tokens("standalone native tests use the project build environment", validator.read(
        "scripts/test-serialized-codec.sh"
    ), ('BUILD_ENV="$PROJECT_DIR/.deps/build-env.sh"', 'scripts/detect-build-environment.sh',
        'source "$BUILD_ENV"', 'ROOT_CONFIG="${ROOT4DUCKDB_ROOT_CONFIG:-$(command -v root-config || true)}"',
        '"$ROOT_CONFIG" --cflags', '"$ROOT_CONFIG" --libs'))
    if build_script.index("check_root_abi") > build_script.index('"$PROJECT_DIR/scripts/test-serialized-codec.sh"'):
        validator.errors.append("ROOT ABI preflight must run before ROOT-linked standalone tests")

    validator.require_tokens("ROOT C++ ABI compatibility gate", build_script, (
        'compiler_release=',
        'compiler_cxx11_abi=',
        'root_release=',
        'root_cxx11_abi=',
        '_GLIBCXX_USE_CXX11_ABI',
        '_GLIBCXX_RELEASE',
        '[ERROR] ROOT/Cling and compiler use different C++11 string ABIs.',
        '[WARN] ROOT/Cling and compiler use different libstdc++ header major versions.',
        'CXX11_ABI matches; required symbols and runtime were checked.',
    ))
    validator.reject_tokens("obsolete ROOT header version ABI gate", build_script, (
        '[ERROR] ROOT/Cling and compiler use different C++ headers.',
        '[ERROR] ROOT/Cling and compiler use incompatible libstdc++ ABI settings.',
    ))

    package = validator.read("scripts/package-release.sh")
    validator.require_tokens("C API release packaging", package, (
        "EXPECTED_CAPI_VERSION",
        '"C_STRUCT"',
        '"root_init_c_api"',
        "root.duckdb_extension",
    ))
    validator.reject_tokens("retired C++ release ABI", package, (
        "root_duckdb_cpp_init",
        "v1.4.5",
    ))

    smoke_host = validator.read("test/loadable_extension_smoke.cpp")
    validator.require_tokens("standalone loadable C API smoke", smoke_host, (
        '#include "duckdb.h"',
        'duckdb_set_config(config, "allow_unsigned_extensions", "true")',
        "duckdb_open_ext(",
        "duckdb_query(",
        "duckdb_value_int64(",
    ))
    validator.reject_tokens("removed C++ DuckDB config member", smoke_host, (
        "config.options.allow_unsigned_extensions",
    ))

    cmake = validator.read("CMakeLists.txt")
    validator.require_tokens("standalone smoke host linkage", cmake, (
        "target_link_libraries(root_loadable_extension_smoke PRIVATE",
        "duckdb_static",
        "dummy_static_extension_loader",
    ))

    native_concurrency = validator.read("test/fixtures/concurrent_root_load.cpp")
    validator.require_tokens("concurrent ROOT load isolation", native_concurrency, (
        "ROOT4DUCKDB_TEST_EXTENSION_PATH",
        "RootLoadSQL()",
        "QuoteSQL(extension_path)",
        'duckdb_set_config(config, "allow_unsigned_extensions", "true")',
        "duckdb_open_ext(",
    ))
    validator.require_tokens("concurrent ROOT load invocation", validator.read("scripts/run-integration-test.sh"), (
        'ROOT4DUCKDB_TEST_EXTENSION_PATH="${ROOT_EXTENSION:-}"',
    ))

    integration = validator.read("scripts/run-integration-test.sh")
    validator.require_tokens("integration coverage", integration, (
        "reader_mode := 'serialized'",
        "catalog_mode := 'sqlite'",
        "raw_validation_entries := 2",
    ))
