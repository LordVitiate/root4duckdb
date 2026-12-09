#ifndef ROOT4DUCKDB_DATASET_ROOT_PATH_PREDICATES_HPP
#define ROOT4DUCKDB_DATASET_ROOT_PATH_PREDICATES_HPP

#include "root4duckdb/reader/root_numeric_buffer.hpp"
#include "root4duckdb/dataset/root_dataset_scan_types.hpp"

namespace duckdb::rootlake
{

class RootDatasetCatalog;
struct DatasetBindData;

bool RequiresTypedDatasetValue(const LogicalType& type);
bool UsesDoubleBackedValueMetadata(const LogicalType& type);
void ParsePathPredicates(const RootDatasetCatalog& catalog, DatasetBindData& bind, const std::string& raw_json);
bool PathPredicateValueMatches(const PathPredicateBinding& predicate, const RootPrimitiveValue& value);
bool PathPredicateEventMatches(const PathPredicateBinding& predicate, const RootNumericBuffer& values);

} // namespace duckdb::rootlake

#endif
