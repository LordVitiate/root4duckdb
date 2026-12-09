#ifndef ROOT4DUCKDB_INDEX_ROOT_INDEX_RECONCILIATION_HPP
#define ROOT4DUCKDB_INDEX_ROOT_INDEX_RECONCILIATION_HPP

#include "root4duckdb/index/root_index_bind_data.hpp"
#include "root4duckdb/index/root_index_build_options.hpp"
#include "root4duckdb/index/root_index_file_plan.hpp"
#include "root4duckdb/index/root_index_global_state.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace duckdb
{
class ClientContext;

namespace rootlake
{

class RootIndexReconciliation final
{
  public:
    RootIndexReconciliation(ClientContext& context, const BuildIndexBindData& bind,
                            const std::vector<std::string>& files, std::string contract);
    RootIndexFilePlan Inspect(const RootIndexBuildOptions& options, idx_t index) const;
    void MarkReused(const std::vector<RootIndexFilePlan>& plans, BuildIndexGlobalState& state) const;
    void CompleteStatuses(const std::vector<RootIndexFilePlan>& plans, BuildIndexGlobalState& state) const;
    bool IsNoop(const std::vector<RootIndexFilePlan>& plans) const;
    void DescribeDryRun(const std::vector<RootIndexFilePlan>& plans, BuildIndexGlobalState& state) const;
    const std::string& Parent() const;
    void Write(ClientContext& context, const std::filesystem::path& staging, const std::string& dataset_id,
               const std::vector<RootIndexFilePlan>& plans, const BuildIndexGlobalState& state) const;

  private:
    struct Fragment
    {
        std::string path, column, file_id, origin, schema;
        uint64_t entries = 0, event_base = 0, values = 0, baskets = 0;
        RootSourceIdentity identity;
        std::string contract;
    };
    struct Source
    {
        std::string uri;
        RootSourceIdentity identity;
        std::vector<Fragment> reused;
        std::vector<std::string> missing;
    };
    std::string parent, tree, contract_id, mode;
    std::vector<std::string> desired_paths;
    std::vector<Source> sources;
    std::vector<std::string> removed;
    bool same_inventory = false;
};

} // namespace rootlake
} // namespace duckdb

#endif
