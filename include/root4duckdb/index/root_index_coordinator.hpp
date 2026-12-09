#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_COORDINATOR_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_COORDINATOR_HPP

#include "root4duckdb/index/root_index_bind_data.hpp"
#include "root4duckdb/index/root_index_build_options.hpp"
#include "root4duckdb/index/root_index_file_plan.hpp"
#include "root4duckdb/index/root_index_global_state.hpp"
#include "duckdb/function/table_function.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace duckdb
{
class ClientContext;

namespace rootlake
{

class RootIndexReconciliation;

class RootIndexCoordinator final
{
  public:
    void Run(ClientContext& context, TableFunctionInput& input) const;

  private:
    RootIndexBuildOptions ConfigureRuntime(ClientContext& context, BuildIndexBindData& bind,
                                           BuildIndexGlobalState& state, const std::vector<std::string>& files) const;
    std::string DatasetId(const BuildIndexBindData& bind, const std::vector<std::string>& files) const;
    idx_t WorkerCount(ClientContext& context, BuildIndexBindData& bind, BuildIndexGlobalState& state,
                      idx_t file_count) const;
    std::vector<RootIndexFilePlan> InspectFiles(ClientContext& context, const RootIndexBuildOptions& options,
                                                const std::vector<std::string>& files, idx_t thread_count,
                                                const BuildIndexBindData& bind, BuildIndexGlobalState& state,
                                                const std::filesystem::path& failure_directory,
                                                const RootIndexReconciliation& reconciliation) const;
    void BuildFiles(ClientContext& context, const RootIndexBuildOptions& options, const std::string& dataset_id,
                    const std::filesystem::path& staging, const std::vector<RootIndexFilePlan>& plans,
                    idx_t thread_count, const BuildIndexBindData& bind, BuildIndexGlobalState& state) const;
    void ValidateBuild(const BuildIndexBindData& bind, const std::filesystem::path& failure_directory,
                       BuildIndexGlobalState& state) const;
};

} // namespace rootlake
} // namespace duckdb

#endif
