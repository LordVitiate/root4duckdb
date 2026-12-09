#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_ACCESS_PLAN_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_ACCESS_PLAN_HPP

#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

namespace duckdb::rootlake
{

void ValidateDatasetAccessPlan(const SchemaBinding& schema, const std::vector<PathLevel>& actual);

} // namespace duckdb::rootlake

#endif
