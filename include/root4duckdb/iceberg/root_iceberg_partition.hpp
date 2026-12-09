#ifndef ROOT4DUCKDB_ICEBERG_ROOT_ICEBERG_PARTITION_HPP
#define ROOT4DUCKDB_ICEBERG_ROOT_ICEBERG_PARTITION_HPP

#include "duckdb/main/client_context.hpp"
#include "iceberg/row/partition_values.h"

#include <memory>
#include <string>
#include <vector>

namespace iceberg
{
class PartitionSpec;
class Schema;
class Table;
}

namespace duckdb::rootlake
{

struct RootIcebergPart
{
    std::string path;
    iceberg::PartitionValues partition;
};

std::shared_ptr<iceberg::PartitionSpec> MakeRootIndexPartitionSpec(const std::string& table,
                                                                 const iceberg::Schema& schema);
std::shared_ptr<iceberg::PartitionSpec> EnsureRootIndexPartitionSpec(const std::string& name,
                                                                   iceberg::Table& table);
std::vector<RootIcebergPart> PrepareRootIndexPartitions(ClientContext& context, const std::string& table,
                                                       const std::vector<std::string>& sources);

} // namespace duckdb::rootlake

#endif
