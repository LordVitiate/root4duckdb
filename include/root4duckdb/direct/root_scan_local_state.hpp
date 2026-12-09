#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_LOCAL_STATE_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_LOCAL_STATE_HPP

#include "root4duckdb/direct/root_scan_types.hpp"
#include "root4duckdb/core/root_file_opener.hpp"
#include "root4duckdb/direct/root_direct_scheduler.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "root4duckdb/reader/root_object_reader.hpp"
#include "root4duckdb/reader/root_path_reader.hpp"
#include "root4duckdb/reader/root_read_result.hpp"
#include "duckdb/function/table_function.hpp"

#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duckdb::rootlake
{
class RootBasketPrefetchQueue;
class RootIoDiagnostic;
}

namespace duckdb::rootlake::direct
{

struct RootScanGlobalState;

struct RootScanLocalState : public LocalTableFunctionState
{
    RootScanLocalState();
    rootlake::RootFileHandle root_file;
    std::unique_ptr<rootlake::RootBasketPrefetchQueue> basket_prefetch;
    std::vector<TBranch*> prefetch_branches;
    bool prefetch_started = false;
    std::unique_ptr<rootlake::RootIoDiagnostic> root_io;
    std::unordered_map<std::string, rootlake::RootObjectReader> root_readers;
    // One canonical reader per projected path; object fallback shares its state.
    std::vector<rootlake::RootPathReader> path_readers;
    std::vector<idx_t> projected_relation_columns;

    const std::vector<EntryInterval>* selected_entries = nullptr;
    uint64_t local_current_row = 0;
    uint64_t local_end_row = 0;
    uint64_t progress_reported_row = 0;

    uint64_t current_entry = std::numeric_limits<uint64_t>::max();
    size_t current_elem_idx = 0;
    std::vector<rootlake::ReadResult> cached_results;
    // Per-current-page source mappings reused by projections and pushed filters.
    std::vector<std::optional<std::pair<idx_t, size_t>>> cached_index_sources;
    bool cursor_entry_active = false;
    bool cursor_has_more = false;
    // A single fixed-member numeric projection uses the shared paged decoder.
    idx_t numeric_page_column = DConstants::INVALID_INDEX;
    // Multi-column scalar siblings use synchronized shared numeric cursors.
    std::vector<idx_t> multi_numeric_page_state_indices;
    bool multi_numeric_page_emitted = false;
    bool multi_numeric_shape_mismatch = false;
    bool has_cached_entry = false;
    bool cached_filters_applied = false;

    bool has_container_columns = false;
    rootlake::RootFilterEvaluator filter_evaluator;

    std::vector<RootSerializedColumnState> serialized_columns;

    std::vector<TBranch*> primitive_tree_branches;
    std::vector<TLeaf*> primitive_tree_leaves;
    bool primitive_tree_requires_read = false;

    bool file_active = false;
    rootlake::RootDirectFileTask file_task;
    std::chrono::steady_clock::time_point file_started;

    void PrefetchEntry(RootScanGlobalState& global, uint64_t entry, uint64_t end);
    ~RootScanLocalState();
};

} // namespace duckdb::rootlake::direct

#endif
