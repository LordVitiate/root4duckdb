#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILDER_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_BUILDER_HPP

#include "root4duckdb/index/root_index_build_options.hpp"
#include "root4duckdb/index/root_index_build_status.hpp"
#include "root4duckdb/index/root_index_file_plan.hpp"
#include "root4duckdb/index/root_index_metadata.hpp"
#include "duckdb/main/client_context.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace duckdb::rootlake
{

/// Inspects one file before parallel index construction.
RootIndexFilePlan InspectRootIndexFile(const RootIndexBuildOptions& options, const std::string& path);

/// Builds format-12 metadata for one ROOT file.
class RootIndexFileBuilder
{
  public:
    /// Captures the shared build configuration and publication identity.
    RootIndexFileBuilder(const RootIndexBuildOptions& options_p, std::string dataset_id_p, std::string snapshot_id_p);

    /// Builds typed file, schema, access, and basket metadata.
    RootIndexBuildStatus Build(ClientContext& context, const RootIndexFilePlan& plan,
                               RootFileIndexMetadata& metadata, std::set<std::string>& written_columns) const;

  private:
    const RootIndexBuildOptions& options;
    std::string dataset_id;
    std::string snapshot_id;
};

} // namespace duckdb::rootlake

#endif
