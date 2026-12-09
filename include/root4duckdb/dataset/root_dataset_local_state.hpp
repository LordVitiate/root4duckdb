#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_LOCAL_STATE_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_LOCAL_STATE_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/dataset/root_dataset_scan_types.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "root4duckdb/reader/root_object_reader.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"
#include "root4duckdb/serialized/root_selection_span_set.hpp"
#include "duckdb/function/table_function.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class TFile;

namespace duckdb::rootlake
{
class RootBasketPrefetchQueue;
class RootIoDiagnostic;

struct DatasetLocalState final : public LocalTableFunctionState
{
    DatasetLocalState();
    ~DatasetLocalState() override;
    std::unique_ptr<TFile> file;
    std::unique_ptr<RootIoDiagnostic> root_io;
    RootObjectReader object_reader;
    RootPathReader path_reader;
    uint64_t reported_serialized_baskets = 0;
    uint64_t reported_serialized_section_reads = 0;
    uint64_t reported_serialized_compressed_bytes = 0;
    uint64_t reported_serialized_entry_bytes = 0;
    uint64_t reported_nested_fixed_direct = 0;
    uint64_t reported_nested_fixed_scratch = 0;
    uint64_t pending_get_entry_calls = 0;
    uint64_t pending_serialized_entry_calls = 0;
    uint64_t pending_serialized_page_calls = 0;
    uint64_t pending_serialized_values = 0;
    uint64_t pending_decoded_values = 0;
    std::vector<std::vector<PathLevel>> predicate_levels;
    // Independent projections; all evaluate at event grain with any/all semantics.
    std::vector<RootPathReader> predicate_readers;
    std::vector<RootNumericBuffer> predicate_buffers;
    std::vector<int32_t> predicate_indices;
    SelectionSpanSet entry_selection = SelectionSpanSet::All();
    bool entry_selection_active = false;
    std::string open_uri;
    std::string open_schema;

    RootBasketTask current_task;
    bool has_task = false;
    uint64_t current_entry = 0;
    RootNumericBuffer typed_values;
    std::vector<int32_t> flat_indices;
    idx_t value_offset = 0;
    uint64_t value_event_fk = 0;
    uint64_t value_entry_id = 0;
    std::string value_source_id;
    idx_t next_task_in_group = 0;
    idx_t task_group_end = 0;
    uint64_t file_cache_bytes = 0;
    std::unique_ptr<RootBasketPrefetchQueue> planned_prefetch_queue;
    idx_t prefetch_group_end = 0;
    uint64_t reported_prefetch_planned = 0;
    uint64_t reported_prefetch_baskets = 0;
    uint64_t reported_prefetch_bytes = 0;
    RootFilterEvaluator filter_evaluator;
    SelectionSpanSet structural_selection = SelectionSpanSet::All();
    std::vector<std::shared_ptr<const SelectionSpanSet::IndexPredicate>> structural_index_predicates;
    bool structural_selection_initialized = false;
    uint32_t debug_output_chunks = 0;
    uint64_t progress_pending_entries = 0;
};

} // namespace duckdb::rootlake

#endif
