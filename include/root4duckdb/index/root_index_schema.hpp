#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_SCHEMA_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_SCHEMA_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

struct RootIndexField
{
    int32_t id;
    const char* name;
    const char* staging_type;

    const char* PhysicalType() const;
};

const std::vector<RootIndexField>& RootIndexFields(const std::string& table);
const RootIndexField* RootIndexPartitionField(const std::string& table);
std::string RootIndexColumnDefinitions(const std::string& table);
std::string RootIndexParquetProjection(const std::string& table);
std::string RootIndexFieldIdsSQL(const std::string& table);

} // namespace duckdb::rootlake

#endif
