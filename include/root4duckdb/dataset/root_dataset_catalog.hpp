#ifndef ROOT4DUCKDB_DATASET_ROOT_DATASET_CATALOG_HPP
#define ROOT4DUCKDB_DATASET_ROOT_DATASET_CATALOG_HPP

#include "root4duckdb/dataset/root_dataset_catalog_types.hpp"

#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace duckdb::rootlake
{

/// Adds the shared SQL catalog named parameters.
void ConfigureRootDatasetCatalogOptions(TypedKwargs& options);

/// Validates a native Iceberg metadata relation.
std::string CatalogRelationSQL(const std::string& source, bool sql_tables);
std::string CatalogIndexRelationSQL(const CatalogSources& sources, const std::string& table,
                                    const std::vector<SchemaBinding>& schemas, const std::string& physical_snapshot);

/// Resolves catalog visibility and typed access plans.
class RootDatasetCatalog final
{
  public:
    RootDatasetCatalog(ClientContext& context_p, const std::string& catalog_path,
                       const named_argument_map_t& parameters);
    RootDatasetCatalog(ClientContext& context_p, CatalogSources sources_p);

    /// Returns the committed physical catalog sources.
    const CatalogSources& Sources() const;
    std::string PathSnapshot(const std::string& logical_path) const;
    /// Loads all compatible variants of the requested logical path.
    DatasetSchemaSet LoadSchemas(const std::string& logical_path) const;
    /// Loads path schemas while returning their common value type.
    std::vector<SchemaBinding> LoadPathSchemas(const std::string& logical_path, LogicalType& value_type,
                                               std::unordered_map<std::string, idx_t>& lookup) const;

  private:
    CatalogSources ResolveSources(const std::string& catalog_path, const named_argument_map_t& parameters) const;

    ClientContext& context;
    CatalogSources sources;
};

} // namespace duckdb::rootlake

#endif
