#ifndef ROOT4DUCKDB_DIRECT_ROOT_SCAN_SCHEMA_BUILDER_HPP
#define ROOT4DUCKDB_DIRECT_ROOT_SCAN_SCHEMA_BUILDER_HPP

#include "root4duckdb/direct/root_scan_bind_data.hpp"

class TFile;

namespace duckdb::rootlake::direct
{

class RootScanSchemaBuilder final
{
  public:
    void BindDirectPrimitives(RootScanBindData& bind_data, TFile& file, const std::string& path_prefix,
                              const std::vector<std::string>& matching_paths,
                              std::vector<std::string>& return_names, std::vector<LogicalType>& return_types) const;
    void BindEmptyResult(RootScanBindData& bind_data, const std::string& path_prefix,
                         std::vector<std::string>& return_names, std::vector<LogicalType>& return_types) const;
    void AddMultiFileIdentityColumns(RootScanBindData& bind_data, std::vector<std::string>& return_names,
                                     std::vector<LogicalType>& return_types) const;

  private:
    void AddEntryIdColumn(RootScanBindData& bind_data, std::vector<std::string>& return_names,
                          std::vector<LogicalType>& return_types) const;
};

} // namespace duckdb::rootlake::direct

#endif
