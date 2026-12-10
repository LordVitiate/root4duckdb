#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_BIND_DATA_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_BIND_DATA_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"
#include "root4duckdb/reader/root_access_options.hpp"
#include "root4duckdb/dataset/root_structural_filter.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "duckdb/function/table_function.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb::rootlake
{

struct DatasetBindData final : public TableFunctionData
{
    unique_ptr<FunctionData> Copy() const override;
    bool Equals(const FunctionData& other) const override;
    bool SupportStatementCache() const override;

    std::string catalog_path;
    std::string logical_path;
    std::string dictionary;
    CatalogSources sources;
    std::vector<SchemaBinding> schemas;
    std::unordered_map<std::string, idx_t> schema_lookup;
    std::vector<std::string> index_names;
    std::vector<PathPredicateBinding> path_predicates;
    std::vector<RootStructuralFilterBinding> structural_filters;
    RootUnsignedFilterRange entry_pruning;
    RootUnsignedFilterRange event_pruning;
    LogicalType value_type;
    idx_t value_column = 0;
    RootAccessOptions root_access;
    bool tree_cache_explicit = false;
    uint64_t coalesce_gap_bytes = 64ULL * 1024ULL;
    bool require_fresh_index = false;
    std::unordered_map<std::string, std::vector<EntryInterval>> entry_selection;
    bool entry_selection_active = false;
    std::shared_ptr<const RootEntryCoordinateSelection> graph_coordinates;
    uint32_t max_open_files = 0;
    uint64_t memory_budget_bytes = 0;
    uint64_t estimated_reader_bytes = 512ULL * 1024ULL * 1024ULL;
    uint64_t row_limit = std::numeric_limits<uint64_t>::max();
    idx_t source_id_column = 0;
    idx_t entry_id_column = 0;
    idx_t estimated_cardinality = 0;
    idx_t event_group_upper_bound = 0;
    bool event_group_ownership = false;
    bool require_disjoint_entries = false;
};

} // namespace duckdb::rootlake

#endif
