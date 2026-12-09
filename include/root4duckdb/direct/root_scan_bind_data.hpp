#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_BIND_DATA_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_BIND_DATA_HPP

#include "root4duckdb/direct/root_scan_types.hpp"
#include "root4duckdb/core/root_entry_intervals.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "root4duckdb/core/root_debug_lifetime_sentinel.hpp"
#include "root4duckdb/reader/root_access_options.hpp"
#include "duckdb/function/table_function.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace duckdb::rootlake::direct
{

struct RootScanBindData : public TableFunctionData
{
    RootDebugLifetimeSentinel lifetime_sentinel{"RootScanBindData"};
    std::string root_path;
    std::string input_specification;
    std::vector<std::string> root_paths;
    idx_t representative_source_id = 0;
    uint64_t bind_open_us = 0;
    std::string tree_name;
    uint64_t total_rows = 0;
    std::vector<RootScanColumn> columns;

    RootScanMode scan_mode;
    rootlake::RootAccessOptions root_access;
    idx_t source_id_column = DConstants::INVALID_INDEX;
    idx_t source_path_column = DConstants::INVALID_INDEX;

    // Conservative optimizer hints for physical entry scheduling. The SQL
    // predicate remains above read_root and is still evaluated by DuckDB.
    RootUnsignedFilterRange entry_pruning;
    EntrySelectionMap entry_selection;
    bool entry_selection_active = false;

    bool IsMultiFile() const;
    bool IsSemanticMode() const noexcept;
    bool IsBrowseMode() const noexcept;
    bool IsPrimitiveTreeMode() const noexcept;
    bool IsHistogramMode() const noexcept;
    bool IsEmptyMode() const noexcept;
    const RootBrowseScanMode* BrowseMode() const noexcept;
    const RootHistogramScanMode* HistogramMode() const noexcept;
    void SelectSemanticMode();
    void SelectBrowseMode(std::vector<std::string> children);
    void SelectPrimitiveTreeMode();
    void SelectHistogramMode(rootlake::RootHistogramBinding binding, std::unique_ptr<TH1> object);
    void SelectEmptyMode();
    ~RootScanBindData() noexcept;
};

} // namespace duckdb::rootlake::direct

#endif
