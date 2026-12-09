#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_TYPES_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_TYPES_HPP

#include "root4duckdb/histogram/root_histogram_types.hpp"
#include "root4duckdb/index/root_filter.hpp"
#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/reader/root_semantic_types.hpp"

#include "duckdb/common/common.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

class TBranch;
class TLeaf;

namespace duckdb::rootlake::direct
{

struct RootPrimitiveBranch
{
    std::string name;
    std::string type_name;
    TBranch* branch = nullptr;
    TLeaf* leaf = nullptr;
};

struct RootSemanticScanMode
{
};
struct RootPrimitiveTreeScanMode
{
};
struct RootEmptyScanMode
{
};

struct RootBrowseScanMode
{
    std::vector<std::string> children;
};

struct RootHistogramScanMode
{
    rootlake::RootHistogramBinding binding;
    std::unique_ptr<TH1> object;
};

using RootScanMode = std::variant<RootSemanticScanMode, RootBrowseScanMode, RootPrimitiveTreeScanMode,
                                  RootHistogramScanMode, RootEmptyScanMode>;

struct RootScanColumn
{
    std::string name;
    std::string logical_path;
    std::string root_class_name;
    std::string primitive_branch_name;
    std::string root_type;
    bool is_string = false;
    std::vector<rootlake::PathLevel> levels;
    std::string index_signature;
    bool is_virtual_index = false;
    std::vector<std::string> index_names;
    LogicalType logical_type = LogicalType::SQLNULL;
};

using RootScanFilterBinding = rootlake::RootFilterBinding;

struct RootSerializedColumnState
{
    idx_t column_id = DConstants::INVALID_INDEX;
    rootlake::RootNumericBuffer values;
    std::vector<int32_t> indices;
    rootlake::RootNumericBuffer page_values;
    std::vector<int32_t> page_indices;
    uint64_t reported_baskets = 0;
    uint64_t reported_compressed_bytes = 0;
    uint64_t reported_entry_bytes = 0;
    uint64_t reported_nested_fixed_direct = 0;
    uint64_t reported_nested_fixed_scratch = 0;
};

enum class CacheResult
{
    CACHED,
    CONTINUE_LOOP,
    BREAK_LOOP
};

} // namespace duckdb::rootlake::direct

#endif
