#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_TYPES_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_SCAN_TYPES_HPP

#include "root4duckdb/dataset/root_dataset_catalog_types.hpp"
#include "root4duckdb/core/root_entry_intervals.hpp"
#include "root4duckdb/reader/root_primitive_value.hpp"
#include "root4duckdb/serialized/root_selection_span_set.hpp"

#include "duckdb/common/common.hpp"
#include "duckdb/common/types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb::rootlake
{

enum class PathPredicateOp
{
    EQ,
    NE,
    LT,
    LE,
    GT,
    GE,
    BETWEEN,
    IN
};

struct PathPredicateBinding
{
    std::string path;
    std::string source_snapshot_id;
    PathPredicateOp op = PathPredicateOp::EQ;
    std::vector<RootPrimitiveValue> values;
    bool require_all_values = false;
    bool select_matching_values = false;
    LogicalType value_type;
    std::vector<SchemaBinding> schemas;
    std::unordered_map<std::string, idx_t> schema_lookup;
};

struct RootEntryCoordinateSelection
{
    std::unordered_map<std::string, std::unordered_map<uint64_t, SelectionSpanSet>> files;
    std::unordered_map<uint64_t, SelectionSpanSet> events;
    bool by_event = false;
    bool by_source = false;
    bool by_entry = false;
    const SelectionSpanSet* Find(const std::string& source, uint64_t entry, uint64_t event) const;
};

struct RootFilePlan
{
    std::string file_id;
    std::string root_uri;
    std::string tree_name;
    std::string schema_id;
    uint64_t event_base = 0;
    uint64_t total_entries = 0;
    uint64_t total_baskets = 0;
    bool selected = false;
};

struct RootBasketTask
{
    idx_t file_plan_idx = 0;
    uint64_t entry_begin = 0;
    uint64_t entry_end = 0;
    uint64_t flat_value_begin = 0;
    uint64_t value_count = 0;
    uint64_t physical_offset = 0;
    uint64_t compressed_size = 0;
    std::shared_ptr<const std::string> section_map;
    uint32_t basket_id = 0;
    uint32_t basket_count = 1;
};

struct RootFileTaskGroup
{
    idx_t begin = 0;
    idx_t end = 0;
    uint64_t cache_bytes = 0;
};

} // namespace duckdb::rootlake

#endif
