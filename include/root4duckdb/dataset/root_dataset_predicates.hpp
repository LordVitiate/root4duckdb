#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_PREDICATES_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_PREDICATES_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"
#include "root4duckdb/index/root_filter.hpp"

namespace duckdb
{
class TableFilter;

namespace rootlake
{
struct DatasetGlobalState;

bool PredicateMetadataMayMatch(const PathPredicateBinding& predicate, const Value& min_value, const Value& max_value,
                               uint64_t nan_count, uint64_t pos_inf_count, uint64_t neg_inf_count,
                               const Value& bloom_value);
bool UsesDoubleBackedValueMetadata(const LogicalType& type);
std::string ZonemapClause(const TableFilter& filter, const std::string& min_expr, const std::string& max_expr,
                          const LogicalType& physical_type);
bool BloomMayContainFilter(const TableFilter& filter, const string& bytes, const LogicalType& physical_type);
bool FilterNeedsBloom(const TableFilter& filter);
void MergeEventRangeIntoGlobal(DatasetGlobalState& global, const RootUnsignedFilterRange& range);
std::string ExactStringFilterClause(const TableFilter& filter, const std::string& column_sql);
bool RejectsAllMaterializedRows(const TableFilter& filter);
std::string IdListSQL(const std::vector<SchemaBinding>& schemas, bool column_ids);

} // namespace rootlake
} // namespace duckdb

#endif
